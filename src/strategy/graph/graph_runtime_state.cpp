#include "strategy/graph/graph_runtime_state.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"

#include <stdexcept>
#include <utility>

namespace {

const CompiledStrategyGraph& checkedGraph(const std::shared_ptr<const CompiledStrategyGraph>& graph) {
    if (!graph) {
        throw std::invalid_argument("GraphRuntimeState requires a compiled graph");
    }
    return *graph;
}

} // namespace

GraphRuntimeState::GraphRuntimeState(
    std::shared_ptr<const CompiledStrategyGraph> graph,
    std::span<const ParameterOverride> overrides
) : graph_(std::move(graph)), parameters_(checkedGraph(graph_), overrides) {
    values_.reserve(graph_->nodes().size());
    for (const auto type : graph_->types()) {
        switch (type) {
            case ScalarType::DOUBLE: values_.emplace_back(0.0); break;
            case ScalarType::INT64: values_.emplace_back(std::int64_t{0}); break;
            case ScalarType::BOOL: values_.emplace_back(false); break;
        }
    }
}

const ParameterSet& GraphRuntimeState::parameters() const noexcept {
    return parameters_;
}

std::span<const ScalarValue> GraphRuntimeState::values() const noexcept {
    return values_;
}
