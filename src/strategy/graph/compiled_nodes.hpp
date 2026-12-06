#pragma once

#include "strategy/graph/nodes.hpp"
#include "instrument/instrument_id.hpp"
#include <variant>

struct CompiledMarketDataNode {
    InstrumentIndex instrument;
    MarketDataField field;
};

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
    ParameterNode
>;
