#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"
#include "strategy/graph/time_series/compilation.hpp"
#include <algorithm>

#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

bool isNumeric(ScalarType type) noexcept {
    return type == ScalarType::DOUBLE || type == ScalarType::INT64;
}

ScalarType promoteNumeric(ScalarType left, ScalarType right) noexcept {
    return left == ScalarType::DOUBLE || right == ScalarType::DOUBLE
        ? ScalarType::DOUBLE : ScalarType::INT64;
}

void require(bool valid, NodeId node, std::string_view reason) {
    if (!valid) {
        throw std::invalid_argument("Node " + std::to_string(node.value()) +
                                    ": " + std::string(reason));
    }
}

} // namespace

CompiledStrategyGraph GraphCompiler::compile(
    const StrategyGraph& graph,
    const InstrumentUniverse& universe
) {
    auto types = analyzeTypes(graph);
    if (!graph.outputDefinition()) {
        throw std::invalid_argument("Graph compilation requires an output definition");
    }
    std::vector<CompiledNode> compiled_nodes;
    compiled_nodes.reserve(graph.size());
    TimeSeriesStateLayout state_layout;
    std::vector<std::size_t> history;
    history.reserve(graph.size());
    for (const auto& node : graph.nodes()) {
        const NodeId id{compiled_nodes.size()};
        const auto required = std::visit([&](const auto& value) -> std::size_t {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ConstantNode> || std::is_same_v<T, ParameterNode> ||
                          std::is_same_v<T, MarketDataNode>) return 0;
            else if constexpr (std::is_same_v<T, TimeSeriesNode>) return timeSeriesHistory(value, history, id);
            else if constexpr (std::is_same_v<T, NotNode>) return history[value.input.value()];
            else if constexpr (std::is_same_v<T, WhereNode>) {
                return std::max({history[value.condition.value()], history[value.when_true.value()], history[value.when_false.value()]});
            } else return std::max(history[value.left.value()], history[value.right.value()]);
        }, node);
        auto compiled_node = std::visit([&](const auto& value) -> CompiledNode {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, MarketDataNode>) {
                try {
                    return CompiledMarketDataNode{universe.index(value.instrument), value.field};
                } catch (const std::out_of_range&) {
                    throw std::out_of_range("Node " + std::to_string(id.value()) +
                        ": MarketDataNode instrument is not part of the universe: " +
                        value.instrument.str());
                }
            } else if constexpr (std::is_same_v<T, TimeSeriesNode>) {
                return compileTimeSeries(value, state_layout);
            } else {
                return value;
            }
        }, node);
        compiled_nodes.push_back(std::move(compiled_node));
        history.push_back(required);
    }

    const auto& output = *graph.outputDefinition();
    CompiledGraphOutput compiled_output{
        output.target_kind, std::vector<NodeId>(universe.size(), NodeId{0}),
        output.emit_when, output.emission_mode
    };
    std::vector<bool> assigned(universe.size(), false);
    for (const auto& target : output.targets) {
        const auto index = [&] {
            try {
                return universe.index(target.instrument);
            } catch (const std::out_of_range&) {
                throw std::out_of_range("Output target instrument is not part of the universe: " +
                                        target.instrument.str());
            }
        }();
        if (assigned[index.value()]) {
            throw std::invalid_argument("Duplicate output target for instrument: " + target.instrument.str());
        }
        compiled_output.targets_by_instrument[index.value()] = target.value;
        assigned[index.value()] = true;
    }
    for (std::size_t offset = 0; offset < assigned.size(); ++offset) {
        if (!assigned[offset]) {
            throw std::invalid_argument("Missing output target for instrument: " +
                                       universe.id(InstrumentIndex{offset}).str());
        }
    }

    std::size_t output_history = 0;
    for (const auto node : compiled_output.targets_by_instrument) output_history = std::max(output_history, history[node.value()]);
    if (compiled_output.emit_when) output_history = std::max(output_history, history[compiled_output.emit_when->value()]);
    return CompiledStrategyGraph{
        std::move(compiled_nodes),
        std::move(types),
        std::vector<ParameterDefinition>(graph.parameters().begin(), graph.parameters().end()),
        std::move(compiled_output),
        universe.ids(), std::move(state_layout), std::move(history), output_history
    };
}

std::vector<ScalarType> GraphCompiler::analyzeTypes(const StrategyGraph& graph) {
    std::vector<ScalarType> types;
    types.reserve(graph.size());
    // The append-only builder requires dependencies to precede their users.
    for (const auto& node : graph.nodes()) {
        const NodeId id{types.size()};
        const auto result = std::visit([&](const auto& value) -> ScalarType {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ConstantNode>) {
                return scalarTypeOf(value.value);
            } else if constexpr (std::is_same_v<T, ParameterNode>) {
                return scalarTypeOf(graph.parameter(value.parameter).default_value);
            } else if constexpr (std::is_same_v<T, MarketDataNode>) {
                return ScalarType::DOUBLE;
            } else if constexpr (std::is_same_v<T, TimeSeriesNode>) {
                return timeSeriesType(value, types, id);
            } else if constexpr (std::is_same_v<T, NotNode>) {
                require(types[value.input.value()] == ScalarType::BOOL,
                        id, "NotNode requires a BOOL input");
                return ScalarType::BOOL;
            } else if constexpr (std::is_same_v<T, WhereNode>) {
                require(types[value.condition.value()] == ScalarType::BOOL,
                        id, "WhereNode requires a BOOL condition");
                const auto yes = types[value.when_true.value()];
                const auto no = types[value.when_false.value()];
                if (yes == no) {
                    return yes;
                }
                require(isNumeric(yes) && isNumeric(no), id,
                        "WhereNode branches must have matching or numeric types");
                return promoteNumeric(yes, no);
            } else {
                const auto left = types[value.left.value()];
                const auto right = types[value.right.value()];
                if constexpr (std::is_same_v<T, CompareNode>) {
                    const bool bool_equality = left == ScalarType::BOOL &&
                        right == ScalarType::BOOL &&
                        (value.operation == ComparisonOperator::EQUAL ||
                         value.operation == ComparisonOperator::NOT_EQUAL);
                    require((isNumeric(left) && isNumeric(right)) || bool_equality,
                            id, "CompareNode requires numeric operands or two BOOL operands for equality/inequality");
                    return ScalarType::BOOL;
                } else if constexpr (std::is_same_v<T, AndNode> || std::is_same_v<T, OrNode>) {
                    constexpr auto reason = std::is_same_v<T, AndNode>
                        ? "AndNode requires BOOL operands" : "OrNode requires BOOL operands";
                    require(left == ScalarType::BOOL && right == ScalarType::BOOL, id, reason);
                    return ScalarType::BOOL;
                } else {
                    static_assert(std::is_same_v<T, AddNode> || std::is_same_v<T, SubtractNode> ||
                                  std::is_same_v<T, MultiplyNode> || std::is_same_v<T, DivideNode>,
                                  "Unhandled graph node type");
                    constexpr auto reason = [] {
                        if constexpr (std::is_same_v<T, AddNode>)
                            return "AddNode requires numeric operands";
                        else if constexpr (std::is_same_v<T, SubtractNode>)
                            return "SubtractNode requires numeric operands";
                        else if constexpr (std::is_same_v<T, MultiplyNode>)
                            return "MultiplyNode requires numeric operands";
                        else
                            return "DivideNode requires numeric operands";
                    }();
                    require(isNumeric(left) && isNumeric(right), id, reason);
                    if constexpr (std::is_same_v<T, DivideNode>) {
                        return ScalarType::DOUBLE;
                    } else {
                        return promoteNumeric(left, right);
                    }
                }
            }
        }, node);
        types.push_back(result);
    }

    if (graph.outputDefinition()) {
        const auto& output = *graph.outputDefinition();
        for (const auto& target : output.targets) {
            require(isNumeric(types[target.value.value()]), target.value,
                    "Output target value must be numeric");
        }
        if (output.emit_when) {
            require(types[output.emit_when->value()] == ScalarType::BOOL,
                    *output.emit_when, "Output emission condition (emit_when) must be BOOL");
        }
    }
    return types;
}
