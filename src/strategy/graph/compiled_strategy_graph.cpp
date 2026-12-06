#include "strategy/graph/compiled_strategy_graph.hpp"

#include <utility>

CompiledStrategyGraph::CompiledStrategyGraph(
    std::vector<CompiledNode> nodes,
    std::vector<ScalarType> types,
    std::vector<ParameterDefinition> parameters,
    CompiledGraphOutput output,
    std::vector<InstrumentId> instrument_ids
) : nodes_(std::move(nodes)),
    types_(std::move(types)),
    parameters_(std::move(parameters)),
    output_(std::move(output)),
    instrument_ids_(std::move(instrument_ids)) {}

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
