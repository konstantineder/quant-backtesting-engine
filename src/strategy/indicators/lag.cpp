#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/detail/numerical_helpers.hpp"

namespace indicators {
Lag::Lag(std::size_t periods) : buffer_(periods) {}
Observation Lag::calculate(std::span<const Observation> values, std::size_t periods) {
    if (!periods) throw std::invalid_argument("Lag periods must be positive");
    for (const auto value : values) detail::validateInput(value);
    return values.size() > periods ? values[values.size() - periods - 1] : Observation{};
}
std::vector<Observation> Lag::batch(std::span<const Observation> values, std::size_t periods) {
    Lag indicator(periods);
    std::vector<Observation> result;
    result.reserve(values.size());
    for (const auto value : values) result.push_back(indicator.update(value));
    return result;
}
Observation Lag::update(Observation input) {
    detail::validateInput(input);
    value_ = buffer_.full() ? buffer_.oldest() : Observation{};
    buffer_.push(input);
    return value_;
}
Observation Lag::value() const noexcept { return value_; }
bool Lag::ready() const noexcept { return value_.has_value(); }
std::size_t Lag::periods() const noexcept { return buffer_.capacity(); }
void Lag::reset() noexcept { buffer_.clear(); value_.reset(); }
} // namespace indicators
