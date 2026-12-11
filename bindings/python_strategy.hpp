#pragma once

#include "api.hpp"
#include "backtesting/backtest_engine.hpp"
#include "strategy/strategy_context.hpp"
#include <pybind11/numpy.h>

namespace python_api {

// Retained contexts own market data and snapshots of this bar's portfolio.
// No references to the run-local Account or PendingOrderBook escape to Python.
class PythonStrategyContext {
public:
    PythonStrategyContext(std::shared_ptr<const HistoricalMarketData> data, const StrategyContext& source);
    const StrategyContext& context() const noexcept;
    py::array_t<double> closeHistory(std::size_t instrument, std::size_t window,
                                    std::size_t lookback) const;
    bool inPosition() const noexcept;
    bool inPosition(std::size_t instrument) const;
    double positionQuantity(std::size_t instrument) const;
    double averageEntryPrice(std::size_t instrument) const;
    double pendingQuantity(std::size_t instrument) const;
    double cash() const noexcept;
    double equity() const noexcept;

private:
    struct PositionSnapshot {
        double quantity;
        double average_entry_price;
        double pending_quantity;
    };
    std::shared_ptr<const HistoricalMarketData> data_;
    StrategyContext context_;
    std::vector<PositionSnapshot> positions_;
    double cash_;
    double equity_;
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
