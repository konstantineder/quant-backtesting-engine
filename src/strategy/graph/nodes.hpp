#pragma once

#include "strategy/graph/node_id.hpp"
#include "instrument/instrument_id.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/parameter_id.hpp"
#include <variant>
#include <vector>
#include "strategy/graph/time_series/time_series_config.hpp"

// Source node (no graph inputs)
struct ConstantNode {
    ScalarValue value;
};

struct NotNode {
    NodeId input;
};

// Binary nodes
struct AddNode {
    NodeId left;
    NodeId right;
};

struct SubtractNode {
    NodeId left;
    NodeId right;
};

struct MultiplyNode {
    NodeId left;
    NodeId right;
};

struct DivideNode {
    NodeId left;
    NodeId right;
};


enum class ComparisonOperator {
    EQUAL,
    NOT_EQUAL,
    GREATER,
    GREATER_EQUAL,
    LESS,
    LESS_EQUAL
};
struct CompareNode {
    ComparisonOperator operation;
    NodeId left;
    NodeId right;
};

struct AndNode {
    NodeId left;
    NodeId right;
};

struct OrNode {
    NodeId left;
    NodeId right;
};

struct WhereNode {
    NodeId condition;
    NodeId when_true;
    NodeId when_false;
};


// Market data nodes
enum class MarketDataField {
    OPEN,
    HIGH,
    LOW,
    CLOSE,
    VOLUME
};
struct MarketDataNode {
    InstrumentId instrument;
    MarketDataField field;
};

struct ParameterNode {
    ParameterId parameter;
};

struct TimeSeriesNode {
    std::vector<NodeId> inputs;
    TimeSeriesConfig config;
};

using Node = std::variant<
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
    MarketDataNode,
    ParameterNode,
    TimeSeriesNode
>;
