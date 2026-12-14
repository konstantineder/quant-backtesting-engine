#include "strategy/graph/time_series/compilation.hpp"
#include <cmath>

void validateTimeSeriesDefinition(const LagNode& node) {
    if (!node.periods) throw std::invalid_argument("Lag periods must be positive");
}
void validateTimeSeriesDefinition(const SMANode& node) {
    if (!node.window) throw std::invalid_argument("SMA window must be positive");
}
void validateTimeSeriesDefinition(const EMANode& node) {
    if (!node.period || !std::isfinite(node.smoothing_factor) ||
        node.smoothing_factor <= 0.0 || node.smoothing_factor > 1.0) {
        throw std::invalid_argument("EMA period must be positive and smoothing factor in (0,1]");
    }
}
void validateTimeSeriesDefinition(const RollingStdNode& node) {
    if (!node.window || node.ddof >= node.window)
        throw std::invalid_argument("RollingStd requires window > 0 and ddof < window");
}
CompiledNode compileTimeSeries(const LagNode& node, std::size_t& next_state_index) {
    return CompiledLagNode{node.input, node.periods, next_state_index++};
}
CompiledNode compileTimeSeries(const SMANode& node, std::size_t& next_state_index) {
    return CompiledSMANode{node.input, node.window, next_state_index++};
}
CompiledNode compileTimeSeries(const EMANode& node, std::size_t& next_state_index) {
    return CompiledEMANode{node.input, node.period, node.smoothing_factor, next_state_index++};
}
CompiledNode compileTimeSeries(const RollingStdNode& node, std::size_t& next_state_index) {
    return CompiledRollingStdNode{node.input, node.window, node.ddof, next_state_index++};
}
