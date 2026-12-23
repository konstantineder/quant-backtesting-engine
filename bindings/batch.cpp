#include "api.hpp"
#include <pybind11/stl.h>


namespace python_api {


void bindBatch(py::module_& module) {    
    py::enum_<BatchBackend>(module, "BatchBackend")
        .value("NATIVE", BatchBackend::NATIVE)
        .value("AUTO", BatchBackend::AUTO)
        .value("PROCESS", BatchBackend::PROCESS);
    py::enum_<BacktestStatus>(module, "BacktestStatus")
        .value("FAILED", BacktestStatus::FAILED)
        .value("SUCCESS", BacktestStatus::SUCCESS);
    py::enum_<BacktestErrorPhase>(module, "BacktestErrorPhase")
        .value("EXECUTION", BacktestErrorPhase::EXECUTION)
        .value("METRICS", BacktestErrorPhase::METRICS)
        .value("INITIALIZATION", BacktestErrorPhase::INITIALIZATION); 
    py::class_<BatchConfig>(module, "BatchConfig")
        .def(py::init([](BatchBackend backend, std::optional<std::size_t> max_workers) {
            return BatchConfig{backend, max_workers};
        }), py::arg("backend") = BatchBackend::AUTO, py::arg("max_workers"));
    py::class_<BacktestError>(module, "BacktestError")
        .def(py::init([](BacktestErrorPhase phase, std::string message) {
            return BacktestError{phase, message};
        }), py::arg("phase"), py::arg("message"));
    py::class_<BacktestResult>(module, "BacktestResult")
        .def(py::init([](
            std::vector<Date> dates,
            std::vector<double> equity_curve,
            ExecutionLog execution_log,
            AccountValuation final_valuation,
            double bars_per_year = TRADING_DAYS_PER_YEAR,
            std::vector<OrderRejection> rejections = {},
            AccountEventLog account_event_log = {},
            std::vector<PortfolioRisk> risk_history = {},
            std::vector<TradingActivitySnapshot> trading_activity_history = {},
            std::vector<StrategySignal> signals = {},
            std::vector<std::string> instruments = {},
            bool signals_recorded = false
        ) {
            return BacktestResult(
                dates,
                equity_curve,
                execution_log,
                final_valuation,
                bars_per_year,
                rejections,
                account_event_log,
                risk_history,
                trading_activity_history,
                signals,
                instruments,
                signals_recorded
            );
        }), py::arg("dates"),
            py::arg("equity_curve"),
            py::arg("execution_log"),
            py::arg("final_valuation"),
            py::arg("bars_per_year") = TRADING_DAYS_PER_YEAR,
            py::arg("rejections") = std::vector<OrderRejection>{},
            py::arg("account_event_log") = AccountEventLog{},
            py::arg("risk_history") = std::vector<PortfolioRisk>{},
            py::arg("trading_activity_history") = std::vector<TradingActivitySnapshot>{},
            py::arg("signals") = std::vector<StrategySignal>{},
            py::arg("instruments") = std::vector<std::string>{},
            py::arg("signals_recorded") = false
        );
}
} // namespace python_api