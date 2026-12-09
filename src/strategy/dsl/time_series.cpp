#include "strategy/dsl/time_series.hpp"
#include "strategy/dsl/expression_access.hpp"

#include <utility>

namespace strategy::dsl {
namespace {

Expression makeTimeSeries(const Expression& input, TimeSeriesConfig config) {
    return detail::ExpressionAccess::timeSeries(input, std::move(config));
}

} // namespace

Expression lag(const Expression& input, std::size_t periods) {
    return makeTimeSeries(input, LagConfig{periods});
}

Expression sma(const Expression& input, std::size_t window) {
    return makeTimeSeries(input, SMAConfig{window});
}

Expression rollingStd(const Expression& input, std::size_t window, std::size_t ddof) {
    return makeTimeSeries(input, RollingStdConfig{window, ddof});
}

Expression returns(const Expression& input, std::size_t periods) {
    return input / lag(input, periods) - 1.0;
}

} // namespace strategy::dsl
