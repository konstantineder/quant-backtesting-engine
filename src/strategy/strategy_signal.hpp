#pragma once

#include "strategy/strategy.hpp"
#include "common/types.hpp"

// An emitted portfolio target at the decision bar's close, not an execution.
struct StrategySignal {
    std::size_t bar_index;
    Date date;
    PortfolioTarget target;
};
