#include "strategy/dsl/expression.hpp"
#include "strategy/dsl/expression_access.hpp"
#include "strategy/dsl/graph_build_state.hpp"

#include <stdexcept>
#include <utility>

namespace strategy::dsl {

Expression::Expression(std::shared_ptr<detail::GraphBuildState> state, NodeId node)
    : state_(std::move(state)), node_(node) {}

NodeId Expression::nodeId() const noexcept { return node_; }

namespace detail {

ScalarValue ScalarLiteral::value() const { return value_; }

const std::shared_ptr<GraphBuildState>& ExpressionAccess::state(const Expression& expression) {
    if (!expression.state_) throw std::logic_error("Expression has been moved from");
    return expression.state_;
}

void ExpressionAccess::requireSameGraph(const Expression& left, const Expression& right) {
    if (state(left).get() != state(right).get()) {
        throw std::invalid_argument("Expressions belong to different graph builders");
    }
}

Expression ExpressionAccess::add(const Expression& anchor, Node node) {
    const auto& owner = state(anchor);
    const auto id = owner->graph.add(std::move(node));
    return Expression{owner, id};
}

Expression ExpressionAccess::constant(const Expression& anchor, ScalarLiteral value) {
    return add(anchor, ConstantNode{value.value()});
}

Expression ExpressionAccess::timeSeries(const Expression& input, TimeSeriesConfig config) {
    const auto& owner = state(input);
    const auto id = owner->graph.timeSeries({input.nodeId()}, std::move(config));
    return Expression{owner, id};
}

} // namespace detail

using detail::ExpressionAccess;

Expression operator+(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, AddNode{left.nodeId(), right.nodeId()});
}

Expression operator+(const Expression& left, detail::ScalarLiteral right) {
    return left + ExpressionAccess::constant(left, right);
}

Expression operator+(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) + right;
}

Expression operator-(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, SubtractNode{left.nodeId(), right.nodeId()});
}

Expression operator-(const Expression& left, detail::ScalarLiteral right) {
    return left - ExpressionAccess::constant(left, right);
}

Expression operator-(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) - right;
}

Expression operator*(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, MultiplyNode{left.nodeId(), right.nodeId()});
}

Expression operator*(const Expression& left, detail::ScalarLiteral right) {
    return left * ExpressionAccess::constant(left, right);
}

Expression operator*(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) * right;
}

Expression operator/(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, DivideNode{left.nodeId(), right.nodeId()});
}

Expression operator/(const Expression& left, detail::ScalarLiteral right) {
    return left / ExpressionAccess::constant(left, right);
}

Expression operator/(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) / right;
}

Expression operator==(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::EQUAL, left.nodeId(), right.nodeId()});
}

Expression operator==(const Expression& left, detail::ScalarLiteral right) {
    return left == ExpressionAccess::constant(left, right);
}

Expression operator==(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) == right;
}

Expression operator!=(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::NOT_EQUAL, left.nodeId(), right.nodeId()});
}

Expression operator!=(const Expression& left, detail::ScalarLiteral right) {
    return left != ExpressionAccess::constant(left, right);
}

Expression operator!=(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) != right;
}

Expression operator<(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::LESS, left.nodeId(), right.nodeId()});
}

Expression operator<(const Expression& left, detail::ScalarLiteral right) {
    return left < ExpressionAccess::constant(left, right);
}

Expression operator<(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) < right;
}

Expression operator<=(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::LESS_EQUAL, left.nodeId(), right.nodeId()});
}

Expression operator<=(const Expression& left, detail::ScalarLiteral right) {
    return left <= ExpressionAccess::constant(left, right);
}

Expression operator<=(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) <= right;
}

Expression operator>(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::GREATER, left.nodeId(), right.nodeId()});
}

Expression operator>(const Expression& left, detail::ScalarLiteral right) {
    return left > ExpressionAccess::constant(left, right);
}

Expression operator>(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) > right;
}

Expression operator>=(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, CompareNode{ComparisonOperator::GREATER_EQUAL, left.nodeId(), right.nodeId()});
}

Expression operator>=(const Expression& left, detail::ScalarLiteral right) {
    return left >= ExpressionAccess::constant(left, right);
}

Expression operator>=(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) >= right;
}

Expression operator&(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, AndNode{left.nodeId(), right.nodeId()});
}

Expression operator&(const Expression& left, detail::ScalarLiteral right) {
    return left & ExpressionAccess::constant(left, right);
}

Expression operator&(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) & right;
}

Expression operator|(const Expression& left, const Expression& right) {
    ExpressionAccess::requireSameGraph(left, right);
    return ExpressionAccess::add(left, OrNode{left.nodeId(), right.nodeId()});
}

Expression operator|(const Expression& left, detail::ScalarLiteral right) {
    return left | ExpressionAccess::constant(left, right);
}

Expression operator|(detail::ScalarLiteral left, const Expression& right) {
    return ExpressionAccess::constant(right, left) | right;
}

Expression operator!(const Expression& input) {
    return ExpressionAccess::add(input, NotNode{input.nodeId()});
}

Expression where(const Expression& condition,
                 const Expression& when_true, const Expression& when_false) {
    ExpressionAccess::requireSameGraph(condition, when_true);
    ExpressionAccess::requireSameGraph(condition, when_false);
    return ExpressionAccess::add(condition,
        WhereNode{condition.nodeId(), when_true.nodeId(), when_false.nodeId()});
}

Expression where(const Expression& condition,
                 const Expression& when_true, detail::ScalarLiteral when_false) {
    ExpressionAccess::requireSameGraph(condition, when_true);
    return where(condition, when_true, ExpressionAccess::constant(condition, when_false));
}

Expression where(const Expression& condition,
                 detail::ScalarLiteral when_true, const Expression& when_false) {
    ExpressionAccess::requireSameGraph(condition, when_false);
    return where(condition, ExpressionAccess::constant(condition, when_true), when_false);
}

Expression where(const Expression& condition,
                 detail::ScalarLiteral when_true, detail::ScalarLiteral when_false) {
    const auto yes = ExpressionAccess::constant(condition, when_true);
    const auto no = ExpressionAccess::constant(condition, when_false);
    return where(condition, yes, no);
}

} // namespace strategy::dsl
