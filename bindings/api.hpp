#pragma once

#include "backtesting/backtest_result.hpp"
#include "market_data/historical_market_data.hpp"
#include "strategy/dsl/graph_builder.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/parameter_set.hpp"
#include <pybind11/pybind11.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace python_api {
namespace py = pybind11;

struct CompiledStrategy {
    std::shared_ptr<const CompiledStrategyGraph> plan;
};

struct RunResult {
    BacktestResult result;
    std::vector<std::vector<double>> positions;
    std::vector<double> cash;
    std::vector<double> realized_pnl;
    std::vector<double> unrealized_pnl;
};

ScalarValue scalar(const py::handle& value);
std::vector<ParameterOverride> overrides(const py::dict& values);
std::shared_ptr<const CompiledStrategyGraph> compile(
    const StrategyGraph& graph, const std::vector<std::string>& instruments
);
Date parseDate(const std::string& value);
std::string formatDate(Date value);
void bindStrategy(py::module_& module);
void bindExecution(py::module_& module);
} // namespace python_api
