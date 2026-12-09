#include "api.hpp"
#include "account/account.hpp"
#include "analytics/account_valuator.hpp"
#include "backtesting/backtest_engine.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph_strategy.hpp"
#include "strategy/mean_reversion_strategy.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include <pybind11/numpy.h>
#include <pybind11/stl.h>
#include <charconv>
#include <cstdio>

namespace python_api {

Date parseDate(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-')
        throw std::invalid_argument("Dates must have YYYY-MM-DD format");
    const auto number = [&](std::size_t offset, std::size_t count) {
        int result = 0;
        const auto [end, error] = std::from_chars(value.data() + offset, value.data() + offset + count, result);
        if (error != std::errc{} || end != value.data() + offset + count)
            throw std::invalid_argument("Invalid date component");
        return result;
    };
    const std::chrono::year_month_day date{std::chrono::year{number(0, 4)},
        std::chrono::month{static_cast<unsigned>(number(5, 2))},
        std::chrono::day{static_cast<unsigned>(number(8, 2))}};
    if (!date.ok()) throw std::invalid_argument("Invalid calendar date");
    return std::chrono::sys_days{date};
}

std::string formatDate(Date value) {
    const std::chrono::year_month_day date{value};
    char text[32];
    std::snprintf(text, sizeof(text), "%04d-%02u-%02u", int(date.year()), unsigned(date.month()), unsigned(date.day()));
    return text;
}

namespace {
using Array = py::array_t<double, py::array::c_style | py::array::forcecast>;
MarketMatrix matrix(const Array& array, std::size_t rows, std::size_t columns) {
    if (!((array.ndim() == 1 && columns == 1 && std::size_t(array.shape(0)) == rows) ||
          (array.ndim() == 2 && std::size_t(array.shape(0)) == rows && std::size_t(array.shape(1)) == columns)))
        throw std::invalid_argument("OHLCV arrays must have shape (dates, instruments); 1D is allowed for one instrument");
    MarketMatrix result(rows, columns);
    for (std::size_t i = 0; i < rows; ++i)
        for (std::size_t j = 0; j < columns; ++j) result(i, j) = array.data()[i * columns + j];
    return result;
}

InstrumentRegistry registryFor(const std::vector<std::string>& ids) {
    InstrumentRegistry registry;
    for (const auto& id : ids) registry.registerInstrument(Equity{id, id});
    return registry;
}
std::vector<std::string> idsFor(const CompiledStrategy& strategy) {
    std::vector<std::string> ids;
    for (const auto& id : strategy.plan->instrumentIds()) ids.push_back(id.str());
    return ids;
}

template<StrategyPolicy S>
RunResult run(S& instance, const InstrumentUniverse& universe, const HistoricalMarketData& data,
              double initial_cash, double bars_per_year, double commission_bps, double slippage_bps,
              TradingConstraintMode mode) {
    BacktestConfig config;
    config.initial_cash = initial_cash;
    config.bars_per_year = bars_per_year;
    config.trading_constraint_mode = mode;
    const BacktestEngine engine{config};
    const ExecutionModel execution{FixedBpsSlippage{slippage_bps}, ProportionalCommission{commission_bps}};
    RunResult output;
    output.result = engine.run(instance, universe, data, execution);
    // Replay the engine's immutable fill log for inspectable per-bar accounting.
    // No Python callback is involved and this does not change engine execution.
    auto account = Account::forUniverse(initial_cash, universe);
    const AccountValuator valuator;
    std::vector<double> prices(universe.size());
    std::size_t fill = 0;
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        while (fill < output.result.fills().size() && output.result.fills()[fill].barIndex() == bar)
            account.applyFill(output.result.fills()[fill++]);
        std::vector<double> positions;
        for (std::size_t slot = 0; slot < universe.size(); ++slot) {
            prices[slot] = data.close(bar, slot);
            positions.push_back(account.position(InstrumentIndex{slot}).quantity());
        }
        const auto valuation = valuator.evaluateWithPrices(account, prices);
        output.positions.push_back(std::move(positions));
        output.cash.push_back(valuation.cash);
        output.realized_pnl.push_back(valuation.realized_pnl);
        output.unrealized_pnl.push_back(valuation.unrealized_pnl);
    }
    return output;
}
template<StrategyPolicy S>
std::vector<std::optional<std::vector<double>>> signals(S& strategy, const HistoricalMarketData& data) {
    std::vector<std::optional<std::vector<double>>> result;
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        const auto decision = strategy.onBar(StrategyContext{data, bar});
        if (!decision) result.push_back(std::nullopt);
        else result.push_back(std::visit([](const auto& target) {
            std::vector<double> values;
            for (std::size_t i = 0; i < target.size(); ++i) values.push_back(target[i]);
            return values;
        }, *decision));
    }
    return result;
}

template<StrategyPolicy S>
py::class_<S> bindNativeStrategy(py::module_& module, const char* name) {
    py::class_<S> strategy(module, name);
    strategy.def("fresh_instance", &S::freshInstance)
        .def_property_readonly("instrument_index", &S::instrumentIndex)
        .def("signals", [](const S& configuration, const HistoricalMarketData& data) {
            std::vector<std::optional<std::vector<double>>> result;
            {
                py::gil_scoped_release release;
                auto instance = configuration.freshInstance();
                result = signals(instance, data);
            }
            return result;
        }, py::arg("data"))
        .def("run", [](const S& configuration, const HistoricalMarketData& data,
                       double cash, double bars_per_year, double commission,
                       double slippage, TradingConstraintMode mode) {
            RunResult result;
            {
                py::gil_scoped_release release;
                const auto registry = registryFor(data.instrumentIds());
                const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
                auto instance = configuration.freshInstance();
                result = run(instance, universe, data, cash, bars_per_year, commission, slippage, mode);
            }
            return result;
        }, py::arg("data"), py::kw_only(), py::arg("initial_cash") = 100000.0,
           py::arg("bars_per_year") = 252.0, py::arg("commission_bps") = 0.0, py::arg("slippage_bps") = 0.0,
           py::arg("trading_constraint_mode") = TradingConstraintMode::UNRESTRICTED);
    return strategy;
}
} // namespace

void bindExecution(py::module_& module) {
    py::enum_<TradingConstraintMode>(module, "TradingConstraintMode")
        .value("UNRESTRICTED", TradingConstraintMode::UNRESTRICTED).value("CASH_ONLY", TradingConstraintMode::CASH_ONLY);
    py::class_<HistoricalMarketData>(module, "HistoricalMarketData")
        .def(py::init([](const std::vector<std::string>& dates, const std::vector<std::string>& ids,
                         const Array& open, const Array& high, const Array& low, const Array& close, const Array& volume) {
            std::vector<Date> parsed;
            for (const auto& date : dates) parsed.push_back(parseDate(date));
            OHLCVData bars{matrix(open, dates.size(), ids.size()), matrix(high, dates.size(), ids.size()),
                          matrix(low, dates.size(), ids.size()), matrix(close, dates.size(), ids.size()),
                          matrix(volume, dates.size(), ids.size())};
            return HistoricalMarketData{std::move(parsed), ids, std::move(bars)};
        }), py::arg("dates"), py::arg("instruments"), py::arg("open"), py::arg("high"),
            py::arg("low"), py::arg("close"), py::arg("volume"))
        .def_property_readonly("num_bars", &HistoricalMarketData::numDates)
        .def_property_readonly("instruments", &HistoricalMarketData::instrumentIds);
    py::class_<Fill>(module, "Fill")
        .def_property_readonly("order_id", [](const Fill& fill) { return fill.orderId().value(); })
        .def_property_readonly("instrument", [](const Fill& fill) { return fill.instrument().value(); })
        .def_property_readonly("quantity", &Fill::quantity)
        .def_property_readonly("price", &Fill::price)
        .def_property_readonly("fee", &Fill::fee)
        .def_property_readonly("bar_index", &Fill::barIndex)
        .def_property_readonly("date", [](const Fill& fill) { return formatDate(fill.date()); });
    py::class_<PerformanceMetrics>(module, "PerformanceMetrics")
        .def_readonly("total_return", &PerformanceMetrics::total_return)
        .def_readonly("max_drawdown", &PerformanceMetrics::max_drawdown)
        .def_readonly("volatility", &PerformanceMetrics::volatility)
        .def_readonly("sharpe_ratio", &PerformanceMetrics::sharpe_ratio)
        .def_readonly("num_bars", &PerformanceMetrics::num_bars);
    py::class_<AccountValuation>(module, "AccountValuation")
        .def_readonly("cash", &AccountValuation::cash)
        .def_readonly("equity", &AccountValuation::equity)
        .def_readonly("position_market_value", &AccountValuation::position_market_value)
        .def_readonly("realized_pnl", &AccountValuation::realized_pnl)
        .def_readonly("unrealized_pnl", &AccountValuation::unrealized_pnl)
        .def_readonly("total_fees", &AccountValuation::total_fees)
        .def_readonly("net_pnl", &AccountValuation::net_pnl)
        .def_readonly("long_market_value", &AccountValuation::long_market_value)
        .def_readonly("short_market_value", &AccountValuation::short_market_value);
    py::class_<RunResult>(module, "BacktestResult")
        .def_property_readonly("dates", [](const RunResult& result) {
            std::vector<std::string> dates;
            for (const auto date : result.result.dates()) dates.push_back(formatDate(date));
            return dates;
        })
        .def_property_readonly("equity_curve", [](const RunResult& r) {
            return std::vector<double>(r.result.equityCurve().begin(), r.result.equityCurve().end());
        })
        .def_property_readonly("fills", [](const RunResult& r) {
            return std::vector<Fill>(r.result.fills().begin(), r.result.fills().end());
        })
        .def_property_readonly("num_rejections", [](const RunResult& r) { return r.result.rejections().size(); })
        .def_property_readonly("final_valuation", [](const RunResult& r) { return r.result.finalValuation(); })
        .def_property_readonly("metrics", [](const RunResult& r) { return r.result.metrics(); })
        .def_readonly("position_history", &RunResult::positions)
        .def_readonly("cash_history", &RunResult::cash)
        .def_readonly("realized_pnl_history", &RunResult::realized_pnl)
        .def_readonly("unrealized_pnl_history", &RunResult::unrealized_pnl);

    bindNativeStrategy<MeanReversionStrategy>(module, "MeanReversionStrategy")
        .def(py::init<std::size_t, std::size_t, double, double>(),
             py::arg("instrument_index") = 0, py::arg("window") = 20,
             py::arg("entry") = 2.0, py::arg("exit") = 0.5)
        .def_property_readonly("window", &MeanReversionStrategy::window)
        .def_property_readonly("entry", &MeanReversionStrategy::entry)
        .def_property_readonly("exit", &MeanReversionStrategy::exit);
    bindNativeStrategy<SmaCrossoverStrategy>(module, "SmaCrossoverStrategy")
        .def(py::init<std::size_t, std::size_t, std::size_t>(),
             py::arg("instrument_index"), py::arg("short_window"), py::arg("long_window"))
        .def_property_readonly("short_window", &SmaCrossoverStrategy::shortWindow)
        .def_property_readonly("long_window", &SmaCrossoverStrategy::longWindow);

    py::class_<CompiledStrategy>(module, "CompiledStrategy")
        .def_property_readonly("required_history", [](const CompiledStrategy& s) { return s.plan->outputRequiredHistory(); })
        .def_property_readonly("num_nodes", [](const CompiledStrategy& s) { return s.plan->nodes().size(); })
        .def("evaluate", [](const CompiledStrategy& strategy, const HistoricalMarketData& data, const py::dict& values) {
            const auto parameters = overrides(values);
            std::vector<std::vector<std::optional<ScalarValue>>> result;
            {
                py::gil_scoped_release release;
                GraphRuntimeState runtime{strategy.plan, parameters};
                const GraphEvaluator evaluator;
                for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
                    const auto evaluated = evaluator.evaluate(StrategyContext{data, bar}, runtime);
                    std::vector<std::optional<ScalarValue>> row;
                    for (std::size_t node = 0; node < evaluated.size(); ++node)
                        row.push_back(runtime.isValid(NodeId{node}) ? std::optional{evaluated[node]} : std::nullopt);
                    result.push_back(std::move(row));
                }
            }
            return result;
        }, py::arg("data"), py::arg("overrides") = py::dict())
        .def("signals", [](const CompiledStrategy& strategy, const HistoricalMarketData& data, const py::dict& values) {
            const auto parameters = overrides(values);
            std::vector<std::optional<std::vector<double>>> result;
            {
                py::gil_scoped_release release;
                GraphStrategy instance{strategy.plan, parameters};
                result = signals(instance, data);
            }
            return result;
        }, py::arg("data"), py::arg("overrides") = py::dict())
        .def("run", [](const CompiledStrategy& strategy, const HistoricalMarketData& data,
                       const py::dict& values, double cash, double bars_per_year,
                       double commission, double slippage, TradingConstraintMode mode) {
            const auto parameters = overrides(values);
            RunResult result;
            {
                py::gil_scoped_release release;
                const auto ids = idsFor(strategy);
                const auto registry = registryFor(ids);
                const auto universe = InstrumentUniverse::fromInstrumentIds(ids, registry);
                GraphStrategy instance{strategy.plan, parameters};
                result = run(instance, universe, data, cash, bars_per_year, commission, slippage, mode);
            }
            return result;
        }, py::arg("data"), py::kw_only(), py::arg("overrides") = py::dict(), py::arg("initial_cash") = 100000.0,
           py::arg("bars_per_year") = 252.0, py::arg("commission_bps") = 0.0, py::arg("slippage_bps") = 0.0,
           py::arg("trading_constraint_mode") = TradingConstraintMode::UNRESTRICTED);
}
} // namespace python_api
