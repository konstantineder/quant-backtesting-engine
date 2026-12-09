#pragma once

#include "strategy/dsl/expression.hpp"
#include "strategy/graph/nodes.hpp"

namespace strategy::dsl::detail {

// Internal construction access shared by the expression and time-series DSL.
// This helper creates handles only after successful graph insertion.
struct ExpressionAccess {
    static const std::shared_ptr<GraphBuildState>& state(const Expression& expression);
    static void requireSameGraph(const Expression& left, const Expression& right);
    static Expression add(const Expression& anchor, Node node);
    static Expression constant(const Expression& anchor, ScalarLiteral value);
    static Expression timeSeries(const Expression& input, TimeSeriesConfig config);
};

} // namespace strategy::dsl::detail
