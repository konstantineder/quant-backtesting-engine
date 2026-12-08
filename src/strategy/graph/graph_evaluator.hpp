#pragma once

#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/parameter_set.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/strategy_context.hpp"
#include <memory>
#include <span>
#include <vector>

class GraphEvaluator {
public:
    // Shares the immutable plan; parameters and result storage are run-local.
    explicit GraphEvaluator(
        std::shared_ptr<const CompiledStrategyGraph> graph,
        std::span<const ParameterOverride> overrides = {}
    );

    [[nodiscard]]
    // Eagerly evaluates every node in dependency order. The returned view
    // remains valid until destruction or buffer ownership changes, but its
    // contents are overwritten by the next call (partially on failure).
    // Instrument order must match the plan. Not safe for concurrent calls
    // on the same evaluator; independent evaluators can share one plan.
    std::span<const ScalarValue> evaluate(
        const StrategyContext& context
    );

private:
    std::shared_ptr<const CompiledStrategyGraph> graph_;
    ParameterSet parameters_;
    std::vector<ScalarValue> values_;
};
