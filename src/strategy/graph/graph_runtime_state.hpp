#pragma once

#include "strategy/graph/node_id.hpp"
#include "strategy/graph/parameter_set.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/time_series/time_series_state.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class CompiledStrategyGraph;

// Owns one run's parameters, buffers and time-series state. The shared,
// immutable plan defines their layout and is read by the stateless evaluator.
class GraphRuntimeState {
public:
    explicit GraphRuntimeState(
        std::shared_ptr<const CompiledStrategyGraph> graph,
        std::span<const ParameterOverride> overrides = {}
    );

    [[nodiscard]]
    const ParameterSet& parameters() const noexcept;

    // Values are initialized to typed zeroes. Evaluation overwrites the same
    // buffer; after an exception its contents may be partially updated.
    [[nodiscard]]
    std::span<const ScalarValue> values() const noexcept;
    [[nodiscard]] bool isValid(NodeId node) const;
    [[nodiscard]] std::span<const std::uint8_t> validity() const noexcept;
    // Stateful evaluation exceptions can leave histories partly advanced.
    // Such a run must be replaced with a fresh runtime, never retried.
    [[nodiscard]] bool failed() const noexcept;

private:
    friend class GraphEvaluator;
    friend void writeObservation(NodeId, Observation, GraphRuntimeState&);

    void initializeStates();
    template<typename Indicator>
    [[nodiscard]] Indicator& state(std::size_t index) {
        return std::get<Indicator>(states_.at(index));
    }

    std::shared_ptr<const CompiledStrategyGraph> graph_;
    ParameterSet parameters_;
    std::vector<ScalarValue> values_;
    std::vector<std::uint8_t> validity_;
    std::vector<TimeSeriesState> states_;
    std::optional<std::size_t> last_bar_index_;
    bool failed_ = false;
};

// Invalid observations are never read as numerical placeholder zeroes.
[[nodiscard]] Observation readObservation(NodeId node, const GraphRuntimeState& runtime);
void writeObservation(NodeId node, Observation observation, GraphRuntimeState& runtime);
