#pragma once

#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/parameter_set.hpp"
#include "strategy/strategy_context.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/strategy.hpp"
#include <memory>
#include <span>
#include <optional>

class GraphStrategy {
public:
    // Each independent backtest needs a fresh instance. Process bars in
    // strictly ascending order; ordinary copies retain emission state.
    explicit GraphStrategy(
        std::shared_ptr<const CompiledStrategyGraph> graph,
        std::span<const ParameterOverride> overrides = {}
    );

    // Share the immutable plan and parameters, but reset all execution state.
    [[nodiscard]] GraphStrategy freshInstance() const;

    [[nodiscard]]
    StrategyDecision onBar(const StrategyContext& context);

private:
    std::shared_ptr<const CompiledStrategyGraph> graph_;
    GraphEvaluator evaluator_;
    GraphRuntimeState runtime_;
    std::optional<PortfolioTarget> previous_emitted_target_;
};
