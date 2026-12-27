#pragma once

#include "backtesting/batch/candidate_id.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/parameter_set.hpp"
#include "backtesting/backtest_config.hpp"
#include "execution/execution_model.hpp"
#include "strategy/strategy_policy.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "strategy/graph_strategy.hpp"

#include <concepts>
#include <functional>
#include <vector>
#include <memory>
#include <type_traits>

using BatchExecutionModel =
    ExecutionModel<FixedBpsSlippage, ProportionalCommission>;

// Owns candidate configuration, sharing only the immutable plan. Runtime state
// is created on demand by makeStrategy(), including override validation.
struct GraphBacktestJob {
    CandidateId id;

    std::shared_ptr<const CompiledStrategyGraph> graph;
    std::vector<ParameterOverride> parameters;

    BacktestConfig config;

    BatchExecutionModel execution_model{
        FixedBpsSlippage{0.0},
        ProportionalCommission{0.0}
    };

    [[nodiscard]]
    GraphStrategy makeStrategy() const {
        return GraphStrategy{graph, parameters};
    }
};


template<typename Factory>
concept StrategyFactory =
    std::invocable<const Factory&> &&
    !std::is_reference_v<std::invoke_result_t<const Factory&>> &&
    StrategyPolicy<std::invoke_result_t<const Factory&>>;

// Factories reconstruct configuration; copying a used strategy is not a reset.
// The concept checks the interface, not independence of captured external state.
template<StrategyFactory Factory>
struct NativeBacktestJob {
    CandidateId id;

    Factory factory;
    std::vector<ParameterOverride> parameters;

    BacktestConfig config;

    BatchExecutionModel execution_model{
        FixedBpsSlippage{0.0},
        ProportionalCommission{0.0}
    };

    [[nodiscard]]
    auto makeStrategy() const {
        return std::invoke(factory);
    }
};
