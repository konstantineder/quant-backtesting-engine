#pragma once

#include "strategy/graph/strategy_graph.hpp"

namespace strategy::dsl::detail {

// Shared construction storage; it never owns Expression handles.
struct GraphBuildState {
    StrategyGraph graph;
};

} // namespace strategy::dsl::detail
