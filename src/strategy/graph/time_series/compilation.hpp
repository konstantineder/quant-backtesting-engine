#pragma once
#include "strategy/graph/compiled_nodes.hpp"
#include <limits>
#include <span>
#include <stdexcept>
#include <string>

void validateTimeSeriesDefinition(const LagNode& node);
void validateTimeSeriesDefinition(const SMANode& node);
void validateTimeSeriesDefinition(const EMANode& node);
void validateTimeSeriesDefinition(const RollingStdNode& node);
CompiledNode compileTimeSeries(const LagNode& node, std::size_t& next_state_index);
CompiledNode compileTimeSeries(const SMANode& node, std::size_t& next_state_index);
CompiledNode compileTimeSeries(const EMANode& node, std::size_t& next_state_index);
CompiledNode compileTimeSeries(const RollingStdNode& node, std::size_t& next_state_index);

template<typename T> requires isTimeSeriesNode<T>
ScalarType timeSeriesType(const T& node, std::span<const ScalarType> types, NodeId id) {
    validateTimeSeriesDefinition(node);
    if (types[node.input.value()] == ScalarType::BOOL)
        throw std::invalid_argument("Node " + std::to_string(id.value()) + ": TimeSeriesNode requires numeric input");
    return ScalarType::DOUBLE;
}
template<typename T> requires isTimeSeriesNode<T>
std::size_t timeSeriesHistory(const T& node, std::span<const std::size_t> history, NodeId id) {
    const auto additional = [&] {
        if constexpr (std::is_same_v<T, LagNode>) return node.periods;
        else if constexpr (std::is_same_v<T, EMANode>) return node.period - 1;
        else return node.window - 1;
    }();
    const auto input = history[node.input.value()];
    if (additional > std::numeric_limits<std::size_t>::max() - input)
        throw std::overflow_error("Node " + std::to_string(id.value()) + ": Required history overflow");
    return input + additional;
}
