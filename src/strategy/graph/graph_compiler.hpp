#pragma once

#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"
#include "instrument/instrument_universe.hpp"
#include <vector>

class StrategyGraph;

class GraphCompiler {
public:
    // Produces an owning plan bound to this universe's instrument ordering.
    // Requires an output target for every instrument in the universe.
    [[nodiscard]]
    static CompiledStrategyGraph compile(
        const StrategyGraph& graph,
        const InstrumentUniverse& universe
    );
    // Returns one type per NodeId, including nodes unused by the output.
    // Validates any output definition without modifying the graph.
    // Structural validity and dependency order are guaranteed by StrategyGraph.
    [[nodiscard]]
    static std::vector<ScalarType> analyzeTypes(const StrategyGraph& graph);
};
