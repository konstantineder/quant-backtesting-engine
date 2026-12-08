#pragma once

#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/graph_runtime_state.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/strategy_context.hpp"
#include <memory>
#include <span>

class GraphEvaluator {
public:
    // Shares only the immutable plan. All mutable data is supplied per call.
    explicit GraphEvaluator(std::shared_ptr<const CompiledStrategyGraph> graph);

    [[nodiscard]]
    // Eagerly evaluates every node in dependency order. The returned view
    // refers to runtime's buffer until destruction or ownership changes. Its
    // contents are overwritten by the next call (partially on failure).
    // Instrument order must match the plan. Not safe for concurrent calls
    // on the same runtime; independent runtimes can share one evaluator.
    // The runtime must originate from the exact same compiled plan object.
    std::span<const ScalarValue> evaluate(
        const StrategyContext& context,
        GraphRuntimeState& runtime
    ) const;

private:
    std::shared_ptr<const CompiledStrategyGraph> graph_;
};
