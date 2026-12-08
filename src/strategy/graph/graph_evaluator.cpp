#include "strategy/graph/graph_evaluator.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace {

const CompiledStrategyGraph& checkedGraph(
    const std::shared_ptr<const CompiledStrategyGraph>& graph
) {
    if (!graph) {
        throw std::invalid_argument("GraphEvaluator requires a compiled graph");
    }
    return *graph;
}

template<typename Exception>
[[noreturn]] void nodeError(NodeId id, const char* reason) {
    throw Exception("Node " + std::to_string(id.value()) + ": " + reason);
}

double number(const ScalarValue& value) {
    if (const auto* real = std::get_if<double>(&value)) {
        return *real;
    }
    return static_cast<double>(std::get<std::int64_t>(value));
}

double finiteResult(double value, NodeId id) {
    if (!std::isfinite(value)) {
        nodeError<std::overflow_error>(id, "Non-finite floating-point result");
    }
    return value;
}

template<typename Operation>
std::int64_t integerArithmetic(std::int64_t left, std::int64_t right, NodeId id) {
    constexpr auto min = std::numeric_limits<std::int64_t>::min();
    constexpr auto max = std::numeric_limits<std::int64_t>::max();
    if constexpr (std::is_same_v<Operation, AddNode>) {
        if ((right > 0 && left > max - right) || (right < 0 && left < min - right)) {
            nodeError<std::overflow_error>(id, "Integer addition overflow");
        }
        return left + right;
    } else if constexpr (std::is_same_v<Operation, SubtractNode>) {
        if ((right > 0 && left < min + right) || (right < 0 && left > max + right)) {
            nodeError<std::overflow_error>(id, "Integer subtraction overflow");
        }
        return left - right;
    } else {
        static_assert(std::is_same_v<Operation, MultiplyNode>);
        // Division-based bounds avoid overflowing in the check itself,
        // including INT64_MIN multiplied by -1 in either operand order.
        const bool overflow = left > 0
            ? ((right > 0 && left > max / right) || (right < 0 && right < min / left))
            : (left < 0 && ((right > 0 && left < min / right) ||
                            (right < 0 && left < max / right)));
        if (overflow) {
            nodeError<std::overflow_error>(id, "Integer multiplication overflow");
        }
        return left * right;
    }
}

template<typename T>
bool compare(T left, T right, ComparisonOperator operation) {
    switch (operation) {
        case ComparisonOperator::EQUAL: return left == right;
        case ComparisonOperator::NOT_EQUAL: return left != right;
        case ComparisonOperator::GREATER: return left > right;
        case ComparisonOperator::GREATER_EQUAL: return left >= right;
        case ComparisonOperator::LESS: return left < right;
        case ComparisonOperator::LESS_EQUAL: return left <= right;
    }
    throw std::logic_error("Unknown compiled comparison operator");
}

double marketValue(const Bar& bar, MarketDataField field) {
    switch (field) {
        case MarketDataField::OPEN: return bar.open;
        case MarketDataField::HIGH: return bar.high;
        case MarketDataField::LOW: return bar.low;
        case MarketDataField::CLOSE: return bar.close;
        case MarketDataField::VOLUME: return bar.volume;
    }
    throw std::logic_error("Unknown compiled market data field");
}

} // namespace

GraphEvaluator::GraphEvaluator(
    std::shared_ptr<const CompiledStrategyGraph> graph,
    std::span<const ParameterOverride> overrides
) : graph_(std::move(graph)),
    parameters_(checkedGraph(graph_), overrides),
    values_(graph_->nodes().size()) {}

std::span<const ScalarValue> GraphEvaluator::evaluate(const StrategyContext& context) {
    const auto ids = graph_->instrumentIds();
    if (context.numInstruments() != ids.size()) {
        throw std::invalid_argument("GraphEvaluator context instrument count does not match compiled universe");
    }
    for (std::size_t offset = 0; offset < ids.size(); ++offset) {
        if (context.instrumentIds()[offset] != ids[offset].str()) {
            throw std::invalid_argument("GraphEvaluator context instrument order differs at index " +
                                        std::to_string(offset));
        }
    }

    const auto nodes = graph_->nodes();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const NodeId id{i};
        values_[i] = std::visit([&](const auto& value) -> ScalarValue {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ConstantNode>) {
                return value.value;
            } else if constexpr (std::is_same_v<T, ParameterNode>) {
                return parameters_.value(value.parameter);
            } else if constexpr (std::is_same_v<T, CompiledMarketDataNode>) {
                const auto result = marketValue(context.bar(value.instrument.value()), value.field);
                if (!std::isfinite(result)) {
                    nodeError<std::domain_error>(id, "Non-finite market data value");
                }
                return result;
            } else if constexpr (std::is_same_v<T, NotNode>) {
                return !std::get<bool>(values_[value.input.value()]);
            } else if constexpr (std::is_same_v<T, WhereNode>) {
                const auto selected = std::get<bool>(values_[value.condition.value()])
                    ? value.when_true : value.when_false;
                const auto& result = values_[selected.value()];
                if (graph_->types()[i] == ScalarType::DOUBLE) {
                    return number(result);
                }
                return result;
            } else {
                const auto& left = values_[value.left.value()];
                const auto& right = values_[value.right.value()];
                if constexpr (std::is_same_v<T, AndNode>) {
                    return std::get<bool>(left) && std::get<bool>(right);
                } else if constexpr (std::is_same_v<T, OrNode>) {
                    return std::get<bool>(left) || std::get<bool>(right);
                } else if constexpr (std::is_same_v<T, CompareNode>) {
                    if (std::holds_alternative<bool>(left)) {
                        return compare(std::get<bool>(left), std::get<bool>(right), value.operation);
                    }
                    if (std::holds_alternative<std::int64_t>(left) &&
                        std::holds_alternative<std::int64_t>(right)) {
                        return compare(std::get<std::int64_t>(left), std::get<std::int64_t>(right), value.operation);
                    }
                    return compare(number(left), number(right), value.operation);
                } else if constexpr (std::is_same_v<T, DivideNode>) {
                    const double denominator = number(right);
                    if (denominator == 0.0) {
                        nodeError<std::domain_error>(id, "Division by zero");
                    }
                    return finiteResult(number(left) / denominator, id);
                } else {
                    static_assert(std::is_same_v<T, AddNode> || std::is_same_v<T, SubtractNode> ||
                                  std::is_same_v<T, MultiplyNode>, "Unhandled compiled node type");
                    if (graph_->types()[i] == ScalarType::INT64) {
                        return integerArithmetic<T>(std::get<std::int64_t>(left),
                                                    std::get<std::int64_t>(right), id);
                    }
                    const double a = number(left);
                    const double b = number(right);
                    if constexpr (std::is_same_v<T, AddNode>) {
                        return finiteResult(a + b, id);
                    } else if constexpr (std::is_same_v<T, SubtractNode>) {
                        return finiteResult(a - b, id);
                    } else {
                        return finiteResult(a * b, id);
                    }
                }
            }
        }, nodes[i]);
    }
    return std::span<const ScalarValue>(values_);
}
