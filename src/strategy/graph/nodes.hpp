#pragma once

#include "strategy/graph/node_id.hpp"
#include "instrument/instrument_id.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/parameter_id.hpp"
#include <variant>
#include <vector>
#include <cstddef>
#include <type_traits>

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

struct LagNode { NodeId input; std::size_t periods; };
struct SMANode { NodeId input; std::size_t window; };
struct EMANode { NodeId input; std::size_t period; double smoothing_factor; };
struct RollingStdNode { NodeId input; std::size_t window; std::size_t ddof = 0; };

template<typename T>
inline constexpr bool isTimeSeriesNode = std::is_same_v<T, LagNode> 
    || std::is_same_v<T, SMANode> 
    || std::is_same_v<T, EMANode>
    || std::is_same_v<T, RollingStdNode>;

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
    LagNode,
    SMANode,
    EMANode,
    RollingStdNode
>;
