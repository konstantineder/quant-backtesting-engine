#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/detail/numerical_helpers.hpp"

namespace indicators {
SMA::SMA(std::size_t window) : buffer_(window) {}

template<typename Range>
SMA::Statistics SMA::accumulate(const Range& values) {
    Statistics result;
    long double correction = 0;
    for (const auto& value : values) {
        const Observation sample{value};
        detail::validateInput(sample);
        if (!sample) continue;
        const long double adjusted = static_cast<long double>(*sample) - correction;
        const long double next = result.sum + adjusted;
        correction = (next - result.sum) - adjusted;
        result.sum = next;
        ++result.valid_count;
    }
    if (!std::isfinite(result.sum)) throw std::overflow_error("Non-finite SMA aggregate");
    return result;
}

Observation SMA::finalize(const Statistics& statistics, std::size_t window) {
    if (window == 0 || statistics.valid_count != window) return std::nullopt;
    return detail::finiteDouble(statistics.sum / statistics.valid_count);
}
Observation SMA::calculate(std::span<const Observation> values) {
    return finalize(accumulate(values), values.size());
}
Observation SMA::calculate(std::span<const double> values) {
    return finalize(accumulate(values), values.size());
}
std::vector<Observation> SMA::batch(std::span<const Observation> values, std::size_t window) {
    SMA indicator(window);
    std::vector<Observation> result;
    result.reserve(values.size());
    for (const auto& value : values) result.push_back(indicator.update(value));
    return result;
}
Observation SMA::update(Observation input) {
    detail::validateInput(input);
    if (buffer_.full()) {
        if (const auto old = buffer_.oldest()) { statistics_.sum -= *old; --statistics_.valid_count; }
    }
    buffer_.push(input);
    if (input) { statistics_.sum += *input; ++statistics_.valid_count; }
    if (!statistics_.valid_count) statistics_.sum = 0;
    if (!std::isfinite(statistics_.sum) || detail::needsRebuild(updates_since_rebuild_, window())) rebuild();
    return value();
}
void SMA::rebuild() {
    statistics_ = accumulate(buffer_);
    updates_since_rebuild_ = 0;
}
Observation SMA::value() const { return finalize(statistics_, window()); }
std::size_t SMA::window() const noexcept { return buffer_.capacity(); }
bool SMA::ready() const noexcept { return buffer_.full() && statistics_.valid_count == window(); }
void SMA::reset() noexcept { buffer_.clear(); statistics_ = {}; updates_since_rebuild_ = 0; }
} // namespace indicators
