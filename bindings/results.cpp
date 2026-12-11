#include "api.hpp"
#include <pybind11/stl.h>

namespace python_api {
namespace {
// Convert stored native spans on demand. No valuation, replay or calculation
// happens in the result binding; returned Python lists own copies of entries.
template<typename T>
std::vector<T> entries(std::span<const T> values) {
    return {values.begin(), values.end()};
}
} // namespace

void bindResults(py::module_& module) {
    py::class_<StrategySignal>(module, "StrategySignal")
        .def_readonly("bar_index", &StrategySignal::bar_index)
        .def_property_readonly("date", [](const StrategySignal& signal) { return formatDate(signal.date); })
        .def_property_readonly("target_kind", [](const StrategySignal& signal) {
            return std::holds_alternative<TargetWeights>(signal.target) ? TargetKind::WEIGHTS : TargetKind::QUANTITIES;
        })
        .def_property_readonly("targets", [](const StrategySignal& signal) {
            return std::visit([](const auto& target) {
                std::vector<double> values;
                values.reserve(target.size());
                for (std::size_t i = 0; i < target.size(); ++i) values.push_back(target[i]);
                return values;
            }, signal.target);
        });
    py::enum_<OrderSide>(module, "OrderSide")
        .value("BUY", OrderSide::BUY).value("SELL", OrderSide::SELL);
    py::enum_<OrderRejectionReason>(module, "OrderRejectionReason")
        .value("INSUFFICIENT_CASH", OrderRejectionReason::INSUFFICIENT_CASH)
        .value("SHORT_SELLING_NOT_ALLOWED", OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
    py::enum_<AccountEventType>(module, "AccountEventType")
        .value("CASH_INTEREST", AccountEventType::CASH_INTEREST)
        .value("BORROWING_COST", AccountEventType::BORROWING_COST)
        .value("SHORT_BORROW_FEE", AccountEventType::SHORT_BORROW_FEE)
        .value("DIVIDEND", AccountEventType::DIVIDEND);

    py::class_<Fill>(module, "Fill")
        .def_property_readonly("order_id", [](const Fill& fill) { return fill.orderId().value(); })
        .def_property_readonly("instrument", [](const Fill& fill) { return fill.instrument().value(); })
        .def_property_readonly("quantity", &Fill::quantity)
        .def_property_readonly("abs_quantity", &Fill::absQuantity)
        .def_property_readonly("side", &Fill::side)
        .def_property_readonly("price", &Fill::price)
        .def_property_readonly("fee", &Fill::fee)
        .def_property_readonly("bar_index", &Fill::barIndex)
        .def_property_readonly("date", [](const Fill& fill) { return formatDate(fill.date()); });
    py::class_<ExecutionLog>(module, "ExecutionLog")
        .def_property_readonly("fills", [](const ExecutionLog& log) { return entries(log.fills()); })
        .def_property_readonly("size", &ExecutionLog::size)
        .def_property_readonly("empty", &ExecutionLog::empty)
        .def("__len__", &ExecutionLog::size)
        .def("at", &ExecutionLog::at, py::return_value_policy::reference_internal, py::arg("index"));
    py::class_<OrderRejection>(module, "OrderRejection")
        .def_property_readonly("order_id", [](const OrderRejection& rejection) { return rejection.order_id.value(); })
        .def_property_readonly("instrument", [](const OrderRejection& rejection) { return rejection.instrument.value(); })
        .def_property_readonly("date", [](const OrderRejection& rejection) { return formatDate(rejection.date); })
        .def_readonly("bar_index", &OrderRejection::bar_index)
        .def_readonly("reason", &OrderRejection::reason);
    py::class_<AccountEvent>(module, "AccountEvent")
        .def_property_readonly("type", &AccountEvent::type)
        .def_property_readonly("amount", &AccountEvent::amount)
        .def_property_readonly("date", [](const AccountEvent& event) { return formatDate(event.date()); })
        .def_property_readonly("bar_index", &AccountEvent::barIndex)
        .def_property_readonly("instrument", [](const AccountEvent& event) -> std::optional<std::size_t> {
            if (const auto instrument = event.instrument()) return instrument->value();
            return std::nullopt;
        });
    py::class_<AccountEventLog>(module, "AccountEventLog")
        .def_property_readonly("events", [](const AccountEventLog& log) { return entries(log.events()); })
        .def("__len__", [](const AccountEventLog& log) { return log.events().size(); });
    py::class_<PerformanceMetrics>(module, "PerformanceMetrics")
        .def_readonly("total_return", &PerformanceMetrics::total_return)
        .def_readonly("annual_return", &PerformanceMetrics::annual_return)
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
        .def_readonly("account_event_pnl", &AccountValuation::account_event_pnl)
        .def_readonly("long_market_value", &AccountValuation::long_market_value)
        .def_readonly("short_market_value", &AccountValuation::short_market_value);
    py::class_<PortfolioRisk>(module, "PortfolioRisk")
        .def_readonly("long_exposure", &PortfolioRisk::long_exposure)
        .def_readonly("short_exposure", &PortfolioRisk::short_exposure)
        .def_readonly("gross_exposure", &PortfolioRisk::gross_exposure)
        .def_readonly("net_exposure", &PortfolioRisk::net_exposure)
        .def_readonly("gross_leverage", &PortfolioRisk::gross_leverage)
        .def_readonly("net_exposure_ratio", &PortfolioRisk::net_exposure_ratio)
        .def_readonly("nonzero_market_value_positions", &PortfolioRisk::nonzero_market_value_positions)
        .def_readonly("largest_position_share", &PortfolioRisk::largest_position_share)
        .def_readonly("herfindahl_index", &PortfolioRisk::herfindahl_index);
    py::class_<TradingActivitySnapshot>(module, "TradingActivitySnapshot")
        .def_readonly("buy_notional", &TradingActivitySnapshot::buy_notional)
        .def_readonly("sell_notional", &TradingActivitySnapshot::sell_notional)
        .def_readonly("gross_traded_notional", &TradingActivitySnapshot::gross_traded_notional)
        .def_readonly("turnover", &TradingActivitySnapshot::turnover);

    // Bind the actual engine result. References retain their owning result;
    // sequence conversions happen only when their properties are accessed.
    py::class_<BacktestResult>(module, "BacktestResult")
        .def_property_readonly("signals", [](const BacktestResult& result) { return entries(result.signals()); })
        .def_property_readonly("instruments", [](const BacktestResult& result) { return entries(result.instruments()); })
        .def_property_readonly("signals_recorded", &BacktestResult::signalsRecorded)
        .def_property_readonly("bars_per_year", &BacktestResult::barsPerYear)
        .def_property_readonly("dates", [](const BacktestResult& result) {
            std::vector<std::string> dates;
            for (const auto date : result.dates()) dates.push_back(formatDate(date));
            return dates;
        })
        .def_property_readonly("equity_curve", [](const BacktestResult& result) { return entries(result.equityCurve()); })
        .def_property_readonly("execution_log", &BacktestResult::executionLog, py::return_value_policy::reference_internal)
        .def_property_readonly("fills", [](const BacktestResult& result) { return entries(result.fills()); })
        .def_property_readonly("final_valuation", &BacktestResult::finalValuation, py::return_value_policy::reference_internal)
        .def_property_readonly("rejections", [](const BacktestResult& result) { return entries(result.rejections()); })
        .def_property_readonly("num_rejections", [](const BacktestResult& result) { return result.rejections().size(); })
        .def_property_readonly("account_event_log", &BacktestResult::accountEventLog, py::return_value_policy::reference_internal)
        .def_property_readonly("risk_history", [](const BacktestResult& result) { return entries(result.riskHistory()); })
        .def_property_readonly("trading_activity_history", [](const BacktestResult& result) { return entries(result.tradingActivityHistory()); })
        .def_property_readonly("metrics", &BacktestResult::metrics, py::return_value_policy::reference_internal)
        .def_property_readonly("num_bars", &BacktestResult::numBars);
}
} // namespace python_api
