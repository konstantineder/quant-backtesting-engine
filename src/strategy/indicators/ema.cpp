#include "strategy/indicators/ema.hpp"
#include "strategy/indicators/detail/numerical_helpers.hpp"

#include <cmath>
#include <stdexcept>

namespace indicators {

void EMA::validateConfiguration(std::size_t period, double smoothing_factor) {
    if (period == 0) throw std::invalid_argument("Period needs to be strictly positive");
    if (!std::isfinite(smoothing_factor) || smoothing_factor <= 0.0 || smoothing_factor > 1.0)
        throw std::invalid_argument("Smoothing factor must be finite and in (0, 1]");
}

EMA::EMA(std::size_t period, double smoothing_factor)
    : period_(period), smoothing_factor_(smoothing_factor) {
    validateConfiguration(period, smoothing_factor);
}

void EMA::advance(Statistics& statistics, Observation input,
                  std::size_t period, double smoothing_factor) {
    detail::validateInput(input);
    if (!input) return;

    if (statistics.valid_count < period) {
        // Compensated summation for the initial SMA seed.
        const long double adjusted = static_cast<long double>(*input) - statistics.initial_correction;
        const long double next = statistics.initial_sum + adjusted;
        statistics.initial_correction = (next - statistics.initial_sum) - adjusted;
        statistics.initial_sum = next;
        if (!std::isfinite(statistics.initial_sum))
            throw std::overflow_error("Non-finite EMA seed aggregate");
        ++statistics.valid_count;
        if (statistics.valid_count == period) statistics.ema = statistics.initial_sum / period;
    } else {
        // alpha * input + (1 - alpha) * previous EMA, using lerp to avoid
        // overflowing the difference between large opposite-sign endpoints.
        statistics.ema = std::lerp(statistics.ema, static_cast<long double>(*input),
                                   static_cast<long double>(smoothing_factor));
    }
}

template<typename Range>
EMA::Statistics EMA::accumulate(const Range& values, double smoothing_factor, std::size_t period) {
    Statistics result;
    for (const auto& value : values) {
        advance(result, Observation{value}, period, smoothing_factor);
        (void)finalize(result, period);
    }
    return result;
}

Observation EMA::finalize(const Statistics& statistics, std::size_t period) {
    if (statistics.valid_count != period) return std::nullopt;
    return detail::finiteDouble(statistics.ema);
}

Observation EMA::calculate(std::span<const Observation> values, double smoothing_factor, std::size_t period) {
    validateConfiguration(period, smoothing_factor);
    return finalize(accumulate(values, smoothing_factor, period), period);
}

Observation EMA::calculate(std::span<const double> values, double smoothing_factor, std::size_t period) {
    validateConfiguration(period, smoothing_factor);
    return finalize(accumulate(values, smoothing_factor, period), period);
}

std::vector<Observation> EMA::batch(std::span<const Observation> values,
                                   double smoothing_factor, std::size_t period) {
    EMA indicator(period, smoothing_factor);
    std::vector<Observation> result;
    result.reserve(values.size());
    for (const auto& value : values) result.push_back(indicator.update(value));
    return result;
}

Observation EMA::update(Observation input) {
    // Commit only after successful validation/calculation, preserving the
    // previous result and seed if an update throws.
    auto next = statistics_;
    advance(next, input, period_, smoothing_factor_);
    const auto result = finalize(next, period_);
    statistics_ = next;
    return result;
}

Observation EMA::value() const { return finalize(statistics_, period_); }
std::size_t EMA::period() const noexcept { return period_; }
bool EMA::ready() const noexcept { return statistics_.valid_count == period_; }
void EMA::reset() noexcept { statistics_ = {}; }

} // namespace indicators
