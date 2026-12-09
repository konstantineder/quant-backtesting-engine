#pragma once

#include "strategy/graph/nodes.hpp"
#include "instrument/instrument_id.hpp"
#include <variant>
#include "strategy/graph/time_series/time_series_state_layout.hpp"

struct CompiledMarketDataNode {
    InstrumentIndex instrument;
    MarketDataField field;
};

struct CompiledLagNode { NodeId input; StateIndex state_index; };
struct CompiledSMANode { NodeId input; StateIndex state_index; };
struct CompiledRollingStdNode { NodeId input; StateIndex state_index; };

using CompiledNode = std::variant<
    ConstantNode,
    AddNode,
    SubtractNode,
    MultiplyNode,
    DivideNode,
    CompareNode,
    AndNode,
    OrNode,
    NotNode,
    WhereNode,
    CompiledMarketDataNode,
    ParameterNode,
    CompiledLagNode,
    CompiledSMANode,
    CompiledRollingStdNode
>;
