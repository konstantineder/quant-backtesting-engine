#include "strategy/graph/graph_runtime_state.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"

#include <stdexcept>
#include <utility>
#include <cmath>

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
) : graph_(std::move(graph)), parameters_(checkedGraph(graph_), overrides),
    validity_(graph_->nodes().size(), 0) {
    initializeStates();
    values_.reserve(graph_->nodes().size());
    for (const auto type : graph_->types()) {
        switch (type) {
            case ScalarType::DOUBLE: values_.emplace_back(0.0); break;
            case ScalarType::INT64: values_.emplace_back(std::int64_t{0}); break;
            case ScalarType::BOOL: values_.emplace_back(false); break;
        }
    }
}

void GraphRuntimeState::initializeStates() {
    states_.reserve(graph_->stateCount());
    for (const auto& node : graph_->nodes()) {
        std::visit([this](const auto& compiled) {
            if constexpr (requires { compiled.createState(); }) {
                if (compiled.state_index != states_.size())
                    throw std::logic_error("Invalid time-series state index");
                states_.emplace_back(compiled.createState());
            }
        }, node);
    }
    if (states_.size() != graph_->stateCount())
        throw std::logic_error("Invalid time-series state count");
}

const ParameterSet& GraphRuntimeState::parameters() const noexcept {
    return parameters_;
}

std::span<const ScalarValue> GraphRuntimeState::values() const noexcept {
    return values_;
}

bool GraphRuntimeState::isValid(NodeId node) const {
    if (node.value() >= validity_.size()) throw std::out_of_range("NodeId out of range");
    return validity_[node.value()] != 0;
}
std::span<const std::uint8_t> GraphRuntimeState::validity() const noexcept { return validity_; }
bool GraphRuntimeState::failed() const noexcept { return failed_; }

Observation readObservation(NodeId node, const GraphRuntimeState& runtime) {
    if (!runtime.isValid(node)) return std::nullopt;
    const auto& value = runtime.values()[node.value()];
    double result;
    if (const auto* real = std::get_if<double>(&value)) result = *real;
    else if (const auto* integer = std::get_if<std::int64_t>(&value)) result = static_cast<double>(*integer);
    else throw std::invalid_argument("Observation input must be numeric");
    if (!std::isfinite(result)) throw std::domain_error("Non-finite observation");
    return result;
}
void writeObservation(NodeId node, Observation observation, GraphRuntimeState& runtime) {
    (void)runtime.isValid(node); // checked bounds, including invalid results
    if (runtime.graph_->types()[node.value()] != ScalarType::DOUBLE) {
        throw std::invalid_argument("Observation output must have DOUBLE type");
    }
    if (observation && !std::isfinite(*observation)) throw std::domain_error("Non-finite observation");
    if (observation) runtime.values_[node.value()] = *observation;
    runtime.validity_[node.value()] = observation.has_value();
}
