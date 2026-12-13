#include "strategy/indicators/rolling_std.hpp"
#include "strategy/indicators/detail/numerical_helpers.hpp"
#include <limits>

namespace indicators {
RollingStd::RollingStd(std::size_t window, std::size_t ddof) : buffer_(window), ddof_(ddof) {
    if (ddof >= window) throw std::invalid_argument("RollingStd requires window > 0 and ddof < window");
}
template<typename Range>
RollingStd::Statistics RollingStd::accumulate(const Range& values) {
    Statistics result;
    long double differences = 0;
    for (const auto value : values) {
        detail::validateInput(value);
        if (!value) continue;
        if (!result.valid_count) result.origin = *value;
        differences += static_cast<long double>(*value) - result.origin;
        ++result.valid_count;
    }
    result.mean = result.valid_count ? differences / result.valid_count : 0;
    for (const auto value : values) {
        if (value) {
            const long double delta = (static_cast<long double>(*value) - result.origin) - result.mean;
            result.m2 += delta * delta;
        }
    }
    if (!std::isfinite(result.mean) || !std::isfinite(result.m2) || result.m2 < 0)
        throw std::overflow_error("Invalid RollingStd aggregate after recovery");
    return result;
}
Observation RollingStd::finalize(const Statistics& statistics, std::size_t window, std::size_t ddof) {
    if (!window || statistics.valid_count != window) return std::nullopt;
    return detail::finiteDouble(std::sqrt(statistics.m2 / (statistics.valid_count - ddof)));
}
Observation RollingStd::calculate(std::span<const Observation> values, std::size_t ddof) {
    if (!values.empty() && ddof >= values.size())
        throw std::invalid_argument("RollingStd requires ddof < window");
    return finalize(accumulate(values), values.size(), ddof);
}
std::vector<Observation> RollingStd::batch(std::span<const Observation> values, std::size_t window, std::size_t ddof) {
    RollingStd indicator(window, ddof);
    std::vector<Observation> result;
    result.reserve(values.size());
    for (const auto value : values) result.push_back(indicator.update(value));
    return result;
}
void RollingStd::rebuild() { statistics_ = accumulate(buffer_); updates_since_rebuild_ = 0; }
Observation RollingStd::value() const { return finalize(statistics_, window(), ddof_); }
std::size_t RollingStd::window() const noexcept { return buffer_.capacity(); }
std::size_t RollingStd::ddof() const noexcept { return ddof_; }
bool RollingStd::ready() const noexcept { return buffer_.full() && statistics_.valid_count == window(); }
void RollingStd::reset() noexcept { buffer_.clear(); statistics_ = {}; updates_since_rebuild_ = 0; }
Observation RollingStd::update(Observation input) {
    detail::validateInput(input);
    const long double previous_m2 = statistics_.m2;
    if (buffer_.full()) {
        if (const auto old = buffer_.oldest()) {
            if (statistics_.valid_count == 1) { statistics_.valid_count = 0; statistics_.origin = 0; statistics_.mean = 0; statistics_.m2 = 0; }
            else {
                const long double delta = (static_cast<long double>(*old) - statistics_.origin) - statistics_.mean;
                const long double next_mean = statistics_.mean - delta / (statistics_.valid_count - 1);
                statistics_.m2 -= delta * ((static_cast<long double>(*old) - statistics_.origin) - next_mean);
                statistics_.mean = next_mean;
                --statistics_.valid_count;
            }
        }
    }
    buffer_.push(input);
    if (input) {
        if (!statistics_.valid_count) statistics_.origin = *input;
        const long double centered = static_cast<long double>(*input) - statistics_.origin;
        const long double delta = centered - statistics_.mean;
        ++statistics_.valid_count;
        statistics_.mean += delta / statistics_.valid_count;
        statistics_.m2 += delta * (centered - statistics_.mean);
    }
    // Tolerance depends on the central moment, never on mean^2 (large offsets).
    const auto tolerance = 64 * std::numeric_limits<long double>::epsilon() *
                           std::max<long double>(1, std::abs(previous_m2));
    // When the final nonconstant observation leaves, cancellation can leave
    // a tiny moment of either sign (or zero). Recompute on this transition
    // to distinguish a constant window from a genuine small variance.
    // Already constant/tiny-variance windows do not trigger this rebuild.
    const bool cancellation = std::isfinite(statistics_.m2) && std::abs(statistics_.m2) <= tolerance &&
                              previous_m2 > tolerance;
    if (std::isfinite(statistics_.m2) && statistics_.m2 < 0 && statistics_.m2 >= -tolerance) statistics_.m2 = 0;
    if (cancellation || !std::isfinite(statistics_.mean) || !std::isfinite(statistics_.m2) || statistics_.m2 < 0 ||
        detail::needsRebuild(updates_since_rebuild_, buffer_.capacity())) {
        rebuild();
        if (!std::isfinite(statistics_.mean) || !std::isfinite(statistics_.m2) || statistics_.m2 < 0) {
            throw std::overflow_error("Invalid RollingStd aggregate after recovery");
        }
    }
    return value();
}

} // namespace indicators
