#include "strategy/graph/compiled_strategy_graph.hpp"

#include <utility>

CompiledStrategyGraph::CompiledStrategyGraph(
    std::vector<CompiledNode> nodes,
    std::vector<ScalarType> types,
    std::vector<ParameterDefinition> parameters,
    CompiledGraphOutput output,
    std::vector<InstrumentId> instrument_ids,
    std::size_t state_count,
    std::vector<std::size_t> required_history,
    std::size_t output_required_history
) : nodes_(std::move(nodes)),
    types_(std::move(types)),
    parameters_(std::move(parameters)),
    output_(std::move(output)),
    instrument_ids_(std::move(instrument_ids)),
    state_count_(state_count),
    required_history_(std::move(required_history)),
    output_required_history_(output_required_history) {}

std::size_t CompiledStrategyGraph::stateCount() const noexcept { return state_count_; }
std::span<const std::size_t> CompiledStrategyGraph::requiredHistory() const noexcept { return required_history_; }
std::size_t CompiledStrategyGraph::outputRequiredHistory() const noexcept { return output_required_history_; }

std::span<const CompiledNode> CompiledStrategyGraph::nodes() const noexcept {
    return std::span(nodes_);
}

std::span<const ScalarType> CompiledStrategyGraph::types() const noexcept {
    return std::span(types_);
}

std::span<const ParameterDefinition> CompiledStrategyGraph::parameters() const noexcept {
    return std::span(parameters_);
}

const CompiledGraphOutput& CompiledStrategyGraph::output() const noexcept {
    return output_;
}

std::span<const InstrumentId> CompiledStrategyGraph::instrumentIds() const noexcept {
    return std::span(instrument_ids_);
}
