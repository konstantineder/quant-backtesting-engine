#pragma once

#include "strategy/graph/parameter_set.hpp"

#include <memory>
#include <span>
#include <vector>
#include <cstdint>
#include <optional>
#include "strategy/runtime/observation.hpp"
#include "strategy/time_series/time_series_runtime_state.hpp"

class CompiledStrategyGraph;

// Owns one run's parameters and result buffer. A shared, immutable plan keeps
// its layout alive and identifies the evaluator with which it is compatible.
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
    [[nodiscard]] const TimeSeriesRuntimeState& timeSeries() const noexcept;
    // Stateful evaluation exceptions can leave histories partly advanced.
    // Such a run must be replaced with a fresh runtime, never retried.
    [[nodiscard]] bool failed() const noexcept;

private:
    friend class GraphEvaluator;
    friend void writeObservation(NodeId, Observation, GraphRuntimeState&);

    std::shared_ptr<const CompiledStrategyGraph> graph_;
    ParameterSet parameters_;
    std::vector<ScalarValue> values_;
    std::vector<std::uint8_t> validity_;
    TimeSeriesRuntimeState time_series_;
    std::optional<std::size_t> last_bar_index_;
    bool failed_ = false;
};
