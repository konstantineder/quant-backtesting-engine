#include "strategy/graph/graph_evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

template<typename Exception>
[[noreturn]] void nodeError(NodeId id, const char* reason) {
    throw Exception("Node " + std::to_string(id.value()) + ": " + reason);
}

template<typename State>
Observation updateAtNode(State& state, Observation input, NodeId node) {
    try { return state.update(input); }
    catch (const std::domain_error& error) { nodeError<std::domain_error>(node, error.what()); }
    catch (const std::overflow_error& error) { nodeError<std::overflow_error>(node, error.what()); }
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

} // namespace

std::span<const ScalarValue> GraphEvaluator::evaluate(
    const StrategyContext& context, GraphRuntimeState& runtime
) const {
    std::fill(runtime.validity_.begin(), runtime.validity_.end(), 0);
    const auto& graph = *runtime.graph_;
    bool evaluation_started = false;
    try {
        if (runtime.failed_) throw std::logic_error("Stateful runtime failed; construct a fresh runtime");
        if (graph.stateCount() != 0 && runtime.last_bar_index_) {
            const auto bar = context.currentIndex();
            if (bar <= *runtime.last_bar_index_ || bar - *runtime.last_bar_index_ != 1) {
                throw std::invalid_argument("Stateful graph requires consecutive bar indices");
            }
        }
        const auto ids = graph.instrumentIds();
        if (context.numInstruments() != ids.size()) {
            throw std::invalid_argument("GraphEvaluator context instrument count does not match compiled universe");
        }
        for (std::size_t offset = 0; offset < ids.size(); ++offset) {
            if (context.instrumentIds()[offset] != ids[offset].str()) {
                throw std::invalid_argument("GraphEvaluator context instrument order differs at index " +
                                            std::to_string(offset));
            }
        }

        evaluation_started = true;
        const auto nodes = graph.nodes();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            const NodeId id{i};
            const auto result = std::visit([&](const auto& value) -> std::optional<ScalarValue> {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, ConstantNode>) {
                    return evaluate_constant(value);
                } else if constexpr (std::is_same_v<T, ParameterNode>) {
                    return evaluate_parameter(value, runtime);
                } else if constexpr (std::is_same_v<T, CompiledMarketDataNode>) {
                    return evaluate_market_data(value, id, context);
                } else if constexpr (std::is_same_v<T, CompiledLagNode>) {
                    return evaluate_lag(value, id, runtime);
                } else if constexpr (std::is_same_v<T, CompiledSMANode>) {
                    return evaluate_sma(value, id, runtime);
                } else if constexpr (std::is_same_v<T, CompiledEMANode>) {
                    return evaluate_ema(value, id, runtime);
                } else if constexpr (std::is_same_v<T, CompiledRollingStdNode>) {
                    return evaluate_rolling_std(value, id, runtime);
                } else if constexpr (std::is_same_v<T, NotNode>) {
                    return evaluate_not(value, runtime);
                } else if constexpr (std::is_same_v<T, WhereNode>) {
                    return evaluate_where(value, id, runtime);
                } else if constexpr (std::is_same_v<T, AndNode>) {
                    return evaluate_and(value, runtime);
                } else if constexpr (std::is_same_v<T, OrNode>) {
                    return evaluate_or(value, runtime);
                } else if constexpr (std::is_same_v<T, CompareNode>) {
                    return evaluate_compare(value, runtime);
                } else if constexpr (std::is_same_v<T, DivideNode>) {
                    return evaluate_divide(value, id, runtime);
                } else if constexpr (std::is_same_v<T, AddNode>) {
                    return evaluate_add(value, id, runtime);
                } else if constexpr (std::is_same_v<T, SubtractNode>) {
                    return evaluate_subtract(value, id, runtime);
                } else if constexpr (std::is_same_v<T, MultiplyNode>) {
                    return evaluate_multiply(value, id, runtime);
                } else {
                    static_assert(!sizeof(T), "Unhandled compiled node type");
                }
            }, nodes[i]);
            if (result) {
                runtime.values_[i] = *result;
                runtime.validity_[i] = 1;
            }
        }
        if (graph.stateCount() != 0) runtime.last_bar_index_ = context.currentIndex();
    } catch (...) {
        std::fill(runtime.validity_.begin(), runtime.validity_.end(), 0);
        if (evaluation_started && graph.stateCount() != 0) runtime.failed_ = true;
        throw;
    }
    return runtime.values();
}

std::optional<ScalarValue> GraphEvaluator::evaluate_constant(const ConstantNode& node) {
    return node.value;
}

std::optional<ScalarValue> GraphEvaluator::evaluate_parameter(
    const ParameterNode& node, const GraphRuntimeState& runtime
) {
    return runtime.parameters_.value(node.parameter);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_market_data(
    const CompiledMarketDataNode& node, NodeId id, const StrategyContext& context
) {
    const auto& bar = context.bar(node.instrument.value());
    double result;
    switch (node.field) {
        case MarketDataField::OPEN: result = bar.open; break;
        case MarketDataField::HIGH: result = bar.high; break;
        case MarketDataField::LOW: result = bar.low; break;
        case MarketDataField::CLOSE: result = bar.close; break;
        case MarketDataField::VOLUME: result = bar.volume; break;
        default: throw std::logic_error("Unknown compiled market data field");
    }
    if (!std::isfinite(result)) {
        nodeError<std::domain_error>(id, "Non-finite market data value");
    }
    return result;
}

std::optional<ScalarValue> GraphEvaluator::evaluate_lag(
    const CompiledLagNode& node, NodeId id, GraphRuntimeState& runtime
) {
    return updateAtNode(runtime.state<indicators::Lag>(node.state_index),
                        readObservation(node.input, runtime), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_sma(
    const CompiledSMANode& node, NodeId id, GraphRuntimeState& runtime
) {
    return updateAtNode(runtime.state<indicators::SMA>(node.state_index),
                        readObservation(node.input, runtime), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_ema(
    const CompiledEMANode& node, NodeId id, GraphRuntimeState& runtime
) {
    return updateAtNode(runtime.state<indicators::EMA>(node.state_index),
                        readObservation(node.input, runtime), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_rolling_std(
    const CompiledRollingStdNode& node, NodeId id, GraphRuntimeState& runtime
) {
    return updateAtNode(runtime.state<indicators::RollingStd>(node.state_index),
                        readObservation(node.input, runtime), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_not(
    const NotNode& node, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.input)) return std::nullopt;
    return !std::get<bool>(runtime.values_[node.input.value()]);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_where(
    const WhereNode& node, NodeId id, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.condition)) return std::nullopt;
    const auto selected = std::get<bool>(runtime.values_[node.condition.value()])
        ? node.when_true : node.when_false;
    if (!runtime.isValid(selected)) return std::nullopt;
    const auto& result = runtime.values_[selected.value()];
    if (runtime.graph_->types()[id.value()] == ScalarType::DOUBLE) return number(result);
    return result;
}

std::optional<ScalarValue> GraphEvaluator::evaluate_and(
    const AndNode& node, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    return std::get<bool>(left) && std::get<bool>(right);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_or(const OrNode& node, const GraphRuntimeState& runtime) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    return std::get<bool>(left) || std::get<bool>(right);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_compare(
    const CompareNode& node, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    const auto compare = [&](auto left, auto right) {
        switch (node.operation) {
            case ComparisonOperator::EQUAL: return left == right;
            case ComparisonOperator::NOT_EQUAL: return left != right;
            case ComparisonOperator::GREATER: return left > right;
            case ComparisonOperator::GREATER_EQUAL: return left >= right;
            case ComparisonOperator::LESS: return left < right;
            case ComparisonOperator::LESS_EQUAL: return left <= right;
        }
        throw std::logic_error("Unknown compiled comparison operator");
    };
    if (std::holds_alternative<bool>(left)) {
        return compare(std::get<bool>(left), std::get<bool>(right));
    }
    if (std::holds_alternative<std::int64_t>(left) && std::holds_alternative<std::int64_t>(right)) {
        return compare(std::get<std::int64_t>(left), std::get<std::int64_t>(right));
    }
    return compare(number(left), number(right));
}

std::optional<ScalarValue> GraphEvaluator::evaluate_divide(
    const DivideNode& node, NodeId id, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    const double denominator = number(right);
    if (denominator == 0.0) nodeError<std::domain_error>(id, "Division by zero");
    return finiteResult(number(left) / denominator, id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_add(
    const AddNode& node, NodeId id, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    if (runtime.graph_->types()[id.value()] == ScalarType::INT64) {
        const auto a = std::get<std::int64_t>(left);
        const auto b = std::get<std::int64_t>(right);
        constexpr auto min = std::numeric_limits<std::int64_t>::min();
        constexpr auto max = std::numeric_limits<std::int64_t>::max();
        if ((b > 0 && a > max - b) || (b < 0 && a < min - b)) {
            nodeError<std::overflow_error>(id, "Integer addition overflow");
        }
        return a + b;
    }
    return finiteResult(number(left) + number(right), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_subtract(
    const SubtractNode& node, NodeId id, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    if (runtime.graph_->types()[id.value()] == ScalarType::INT64) {
        const auto a = std::get<std::int64_t>(left);
        const auto b = std::get<std::int64_t>(right);
        constexpr auto min = std::numeric_limits<std::int64_t>::min();
        constexpr auto max = std::numeric_limits<std::int64_t>::max();
        if ((b > 0 && a < min + b) || (b < 0 && a > max + b)) {
            nodeError<std::overflow_error>(id, "Integer subtraction overflow");
        }
        return a - b;
    }
    return finiteResult(number(left) - number(right), id);
}

std::optional<ScalarValue> GraphEvaluator::evaluate_multiply(
    const MultiplyNode& node, NodeId id, const GraphRuntimeState& runtime
) {
    if (!runtime.isValid(node.left) || !runtime.isValid(node.right)) return std::nullopt;
    const auto& left = runtime.values_[node.left.value()];
    const auto& right = runtime.values_[node.right.value()];
    if (runtime.graph_->types()[id.value()] == ScalarType::INT64) {
        const auto a = std::get<std::int64_t>(left);
        const auto b = std::get<std::int64_t>(right);
        constexpr auto min = std::numeric_limits<std::int64_t>::min();
        constexpr auto max = std::numeric_limits<std::int64_t>::max();
        // Division-based bounds also handle INT64_MIN multiplied by -1.
        const bool overflow = a > 0
            ? ((b > 0 && a > max / b) || (b < 0 && b < min / a))
            : (a < 0 && ((b > 0 && a < min / b) || (b < 0 && a < max / b)));
        if (overflow) nodeError<std::overflow_error>(id, "Integer multiplication overflow");
        return a * b;
    }
    return finiteResult(number(left) * number(right), id);
}
