#include "strategy/graph/time_series/compilation.hpp"
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

void validateTimeSeriesDefinition(const TimeSeriesNode& node) {
    if (node.inputs.size() != 1) throw std::invalid_argument("TimeSeriesNode requires exactly one input");
    std::visit([](const auto& config) { validate(config); }, node.config);
}
ScalarType timeSeriesType(const TimeSeriesNode& node, std::span<const ScalarType> types, NodeId id) {
    validateTimeSeriesDefinition(node);
    if (types[node.inputs[0].value()] == ScalarType::BOOL) {
        throw std::invalid_argument("Node " + std::to_string(id.value()) + ": TimeSeriesNode requires numeric input");
    }
    return ScalarType::DOUBLE;
}
CompiledNode compileTimeSeries(const TimeSeriesNode& node, TimeSeriesStateLayout& layout) {
    return std::visit([&](const auto& config) -> CompiledNode {
        using C = std::decay_t<decltype(config)>;
        if constexpr (std::is_same_v<C, LagConfig>) {
            const auto index = layout.lag_states.size();
            layout.lag_states.push_back(config);
            return CompiledLagNode{node.inputs[0], index};
        } else if constexpr (std::is_same_v<C, SMAConfig>) {
            const auto index = layout.sma_states.size();
            layout.sma_states.push_back(config);
            return CompiledSMANode{node.inputs[0], index};
        } else {
            static_assert(std::is_same_v<C, RollingStdConfig>);
            const auto index = layout.rolling_std_states.size();
            layout.rolling_std_states.push_back(config);
            return CompiledRollingStdNode{node.inputs[0], index};
        }
    }, node.config);
}
std::size_t timeSeriesHistory(const TimeSeriesNode& node, std::span<const std::size_t> history, NodeId id) {
    const auto additional = std::visit([](const auto& config) {
        using C = std::decay_t<decltype(config)>;
        if constexpr (std::is_same_v<C, LagConfig>) return config.periods;
        else return config.window - 1;
    }, node.config);
    const auto input = history[node.inputs[0].value()];
    if (additional > std::numeric_limits<std::size_t>::max() - input) {
        throw std::overflow_error("Node " + std::to_string(id.value()) + ": Required history overflow");
    }
    return input + additional;
}
