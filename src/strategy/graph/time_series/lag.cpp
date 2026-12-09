#include "strategy/graph/time_series/lag.hpp"
#include "strategy/graph/time_series/numerical_helpers.hpp"
#include <stdexcept>

void validate(const LagConfig& config) {
    if (config.periods == 0) throw std::invalid_argument("Lag periods must be positive");
}
LagState::LagState(const LagConfig& config) : buffer((validate(config), config.periods)) {}
Observation update(LagState& state, Observation input) {
    time_series_detail::validateInput(input);
    const auto result = state.buffer.full() ? state.buffer.oldest() : Observation{};
    state.buffer.push(input);
    return result;
}
