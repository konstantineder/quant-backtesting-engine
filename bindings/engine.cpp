#include "api.hpp"
#include "python_strategy.hpp"
#include "backtesting/backtest_engine.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "strategy/graph_strategy.hpp"
#include "strategy/mean_reversion_strategy.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include <pybind11/stl.h>

namespace python_api {
namespace {
using BoundExecutionModel = ExecutionModel<FixedBpsSlippage, ProportionalCommission>;

// Register concrete instantiations of the existing native member template.
// This is a direct member-function binding: the C++ engine owns the bar loop
// and mutates the caller's strategy exactly as it does for native callers.
template<StrategyPolicy S>
void bindRun(py::class_<BacktestEngine>& engine) {
    engine.def("run", &BacktestEngine::run<S, BoundExecutionModel>,
        py::arg("strategy"), py::arg("universe"), py::arg("data"),
        py::arg("execution_model") = BoundExecutionModel{FixedBpsSlippage{0}, ProportionalCommission{0}},
        py::call_guard<py::gil_scoped_release>());
}
} // namespace

void bindEngine(py::module_& module) {
    py::class_<InstrumentRegistry>(module, "InstrumentRegistry")
        .def(py::init([](const std::vector<std::string>& ids) {
            InstrumentRegistry registry;
            for (const auto& id : ids) registry.registerInstrument(Equity{id, id});
            return registry;
        }), py::arg("equities") = std::vector<std::string>{})
        .def("register_equity", [](InstrumentRegistry& registry, const std::string& id) {
            registry.registerInstrument(Equity{id, id});
        }, py::arg("instrument"))
        .def("contains", &InstrumentRegistry::contains, py::arg("instrument"))
        .def_property_readonly("size", &InstrumentRegistry::size);
    py::class_<InstrumentUniverse>(module, "InstrumentUniverse")
        .def(py::init([](const std::vector<std::string>& ids, const InstrumentRegistry& registry) {
            return InstrumentUniverse::fromInstrumentIds(ids, registry);
        }), py::arg("instruments"), py::arg("registry"), py::keep_alive<1, 3>())
        .def_property_readonly("instruments", [](const InstrumentUniverse& universe) {
            std::vector<std::string> ids;
            for (const auto& id : universe.ids()) ids.push_back(id.str());
            return ids;
        })
        .def_property_readonly("size", &InstrumentUniverse::size);

    py::class_<DividendPayment>(module, "DividendPayment")
        .def(py::init([](std::size_t instrument, const std::string& date, double amount) {
            return DividendPayment{InstrumentIndex{instrument}, parseDate(date), amount};
        }), py::arg("instrument"), py::arg("date"), py::arg("amount_per_unit"))
        .def_property("instrument", [](const DividendPayment& payment) { return payment.instrument.value(); },
            [](DividendPayment& payment, std::size_t instrument) { payment.instrument = InstrumentIndex{instrument}; })
        .def_property("date", [](const DividendPayment& payment) { return formatDate(payment.date); },
            [](DividendPayment& payment, const std::string& date) { payment.date = parseDate(date); })
        .def_readwrite("amount_per_unit", &DividendPayment::amount_per_unit);
    py::class_<FinancingConfig>(module, "FinancingConfig")
        .def(py::init([](double interest, double borrowing, double short_borrow, double day_count,
                         std::vector<DividendPayment> dividends) {
            return FinancingConfig{interest, borrowing, short_borrow, day_count, std::move(dividends)};
        }), py::arg("cash_interest_rate") = 0.0, py::arg("borrowing_rate") = 0.0,
            py::arg("short_borrow_rate") = 0.0, py::arg("day_count_basis") = 365.0,
            py::arg("dividends") = std::vector<DividendPayment>{})
        .def_readwrite("cash_interest_rate", &FinancingConfig::cash_interest_rate)
        .def_readwrite("borrowing_rate", &FinancingConfig::borrowing_rate)
        .def_readwrite("short_borrow_rate", &FinancingConfig::short_borrow_rate)
        .def_readwrite("day_count_basis", &FinancingConfig::day_count_basis)
        .def_readwrite("dividends", &FinancingConfig::dividends);
    py::class_<BacktestConfig>(module, "BacktestConfig")
        .def(py::init([](double initial_cash, double bars_per_year, TradingConstraintMode mode, FinancingConfig financing,
                         bool record_signals) {
            return BacktestConfig{initial_cash, bars_per_year, mode, std::move(financing), record_signals};
        }), py::arg("initial_cash") = 100000.0, py::arg("bars_per_year") = 252.0,
            py::arg("trading_constraint_mode") = TradingConstraintMode::UNRESTRICTED,
            py::arg("financing") = FinancingConfig{}, py::arg("record_signals") = true)
        .def_readwrite("initial_cash", &BacktestConfig::initial_cash)
        .def_readwrite("bars_per_year", &BacktestConfig::bars_per_year)
        .def_readwrite("trading_constraint_mode", &BacktestConfig::trading_constraint_mode)
        .def_readwrite("financing", &BacktestConfig::financing)
        .def_readwrite("record_signals", &BacktestConfig::record_signals);
    py::class_<BoundExecutionModel>(module, "ExecutionModel")
        .def(py::init([](double commission, double slippage) {
            return BoundExecutionModel{FixedBpsSlippage{slippage}, ProportionalCommission{commission}};
        }), py::arg("commission_bps") = 0.0, py::arg("slippage_bps") = 0.0)
        .def_property_readonly("commission_bps", [](const BoundExecutionModel& model) { return model.commission().bps(); })
        .def_property_readonly("slippage_bps", [](const BoundExecutionModel& model) { return model.slippage().bps(); });

    py::class_<BacktestEngine> engine(module, "BacktestEngine");
    engine.def(py::init<BacktestConfig>(), py::arg("config") = BacktestConfig{})
        // Return a copy: Python mutation must not bypass native engine validation.
        .def_property_readonly("config", [](const BacktestEngine& value) { return value.config(); },
            "A detached configuration snapshot; changes do not affect this engine.");
    bindRun<MeanReversionStrategy>(engine);
    bindRun<SmaCrossoverStrategy>(engine);
    bindRun<StatefulSmaCrossoverStrategy>(engine);
    bindRun<GraphStrategy>(engine);
    // A reusable plan creates an independent runtime for each invocation.
    engine.def("run", [](const BacktestEngine& engine, const CompiledStrategy& compiled,
                         const InstrumentUniverse& universe, const HistoricalMarketData& data,
                         const BoundExecutionModel& execution) {
        GraphStrategy strategy{compiled.plan};
        py::gil_scoped_release release;
        return engine.run(strategy, universe, data, execution);
    }, py::arg("strategy"), py::arg("universe"), py::arg("data"),
       py::arg("execution_model") = BoundExecutionModel{FixedBpsSlippage{0}, ProportionalCommission{0}});
    bindPythonStrategyRun(engine);
}
} // namespace python_api
