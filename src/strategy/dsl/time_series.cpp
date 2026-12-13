#include "strategy/dsl/time_series.hpp"
#include "strategy/dsl/expression_access.hpp"

#include <utility>

namespace strategy::dsl {
Expression lag(const Expression& input, std::size_t periods) {
    return detail::ExpressionAccess::add(input, LagNode{input.nodeId(), periods});
}
Expression sma(const Expression& input, std::size_t window) {
    return detail::ExpressionAccess::add(input, SMANode{input.nodeId(), window});
}
Expression rollingStd(const Expression& input, std::size_t window, std::size_t ddof) {
    return detail::ExpressionAccess::add(input, RollingStdNode{input.nodeId(), window, ddof});
}

Expression returns(const Expression& input, std::size_t periods) {
    return input / lag(input, periods) - 1.0;
}

} // namespace strategy::dsl
