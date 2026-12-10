#pragma once

#include "api.hpp"
#include "backtesting/backtest_engine.hpp"
#include "strategy/strategy_context.hpp"
#include <pybind11/numpy.h>

namespace python_api {

// A retained Python context owns the data and fixes its historical boundary.
// The native StrategyContext remains the authority for market-data access.
class PythonStrategyContext {
public:
    PythonStrategyContext(std::shared_ptr<const HistoricalMarketData> data, std::size_t bar);
    const StrategyContext& context() const noexcept;
    py::array_t<double> closeHistory(std::size_t instrument, std::size_t window,
                                    std::size_t lookback) const;

private:
    std::shared_ptr<const HistoricalMarketData> data_;
    StrategyContext context_;
};

// Per-run policy bridge. Construct and destroy under the GIL; acquire it for
// callbacks while the native engine runs with the GIL released.
class PythonStrategyAdapter {
public:
    PythonStrategyAdapter(const py::object& strategy,
                          std::shared_ptr<const HistoricalMarketData> data);
    StrategyDecision onBar(const StrategyContext& context);

private:
    py::object callback_;
    std::shared_ptr<const HistoricalMarketData> data_;
};

void bindPythonStrategy(py::module_& module);
void bindPythonStrategyRun(py::class_<BacktestEngine>& engine);

} // namespace python_api
