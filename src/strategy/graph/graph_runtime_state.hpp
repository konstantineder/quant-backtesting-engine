#pragma once

#include "strategy/graph/parameter_set.hpp"

#include <memory>
#include <span>
#include <vector>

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

private:
    friend class GraphEvaluator;

    std::shared_ptr<const CompiledStrategyGraph> graph_;
    ParameterSet parameters_;
    std::vector<ScalarValue> values_;
};
