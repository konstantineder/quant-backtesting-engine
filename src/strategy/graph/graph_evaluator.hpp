#pragma once

#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/graph_runtime_state.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/strategy_context.hpp"
#include <optional>
#include <span>

class GraphEvaluator {
public:
    // Stateless: the supplied runtime owns its compiled plan and mutable data.

    [[nodiscard]]
    // Eagerly evaluates every node in dependency order. The returned view
    // refers to runtime's buffer until destruction or ownership changes. Its
    // contents are overwritten by the next call (partially on failure).
    // Instrument order must match the plan. Not safe for concurrent calls
    // on the same runtime; independent runtimes can share one evaluator.
    std::span<const ScalarValue> evaluate(
        const StrategyContext& context,
        GraphRuntimeState& runtime
    ) const;

private:
    static std::optional<ScalarValue> evaluate_constant(const ConstantNode& node);
    static std::optional<ScalarValue> evaluate_parameter(
        const ParameterNode& node, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_market_data(
        const CompiledMarketDataNode& node, NodeId id, const StrategyContext& context
    );
    static std::optional<ScalarValue> evaluate_lag(
        const CompiledLagNode& node, NodeId id, GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_sma(
        const CompiledSMANode& node, NodeId id, GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_ema(
        const CompiledEMANode& node, NodeId id, GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_rolling_std(
        const CompiledRollingStdNode& node, NodeId id, GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_not(const NotNode& node, const GraphRuntimeState& runtime);
    static std::optional<ScalarValue> evaluate_where(
        const WhereNode& node, NodeId id, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_and(const AndNode& node, const GraphRuntimeState& runtime);
    static std::optional<ScalarValue> evaluate_or(const OrNode& node, const GraphRuntimeState& runtime);
    static std::optional<ScalarValue> evaluate_compare(
        const CompareNode& node, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_divide(
        const DivideNode& node, NodeId id, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_add(
        const AddNode& node, NodeId id, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_subtract(
        const SubtractNode& node, NodeId id, const GraphRuntimeState& runtime
    );
    static std::optional<ScalarValue> evaluate_multiply(
        const MultiplyNode& node, NodeId id, const GraphRuntimeState& runtime
    );
};
