#pragma once

#include "strategy/strategy.hpp"

#include <concepts>

// A mutable, caller-owned strategy. No inheritance, copying, cloning or default
// construction is required. nullopt means HOLD; a present decision carries a
// complete weight or quantity target, including an explicit all-zero FLATTEN.
template<typename T>
concept StrategyPolicy = requires(
    T& strategy,
    const StrategyContext& context
) {
    { strategy.onBar(context) } -> std::same_as<StrategyDecision>;
};
