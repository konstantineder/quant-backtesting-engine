#pragma once

#include "strategy/graph/nodes.hpp"
#include "instrument/instrument_id.hpp"
#include <variant>
#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/ema.hpp"
#include "strategy/indicators/rolling_std.hpp"

struct CompiledMarketDataNode {
    InstrumentIndex instrument;
    MarketDataField field;
};

struct CompiledLagNode {
    NodeId input;
    std::size_t periods;
    std::size_t state_index;
    [[nodiscard]] indicators::Lag createState() const;
};
struct CompiledSMANode {
    NodeId input;
    std::size_t window;
    std::size_t state_index;
    [[nodiscard]] indicators::SMA createState() const;
};
struct CompiledEMANode {
    NodeId input;
    std::size_t period;
    double smoothing_factor;
    std::size_t state_index;
    [[nodiscard]] indicators::EMA createState() const;
};
struct CompiledRollingStdNode {
    NodeId input;
    std::size_t window;
    std::size_t ddof;
    std::size_t state_index;
    [[nodiscard]] indicators::RollingStd createState() const;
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
    ParameterNode,
    CompiledLagNode,
    CompiledSMANode,
    CompiledEMANode,
    CompiledRollingStdNode
>;
