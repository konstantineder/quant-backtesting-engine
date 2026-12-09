#include "strategy/graph/time_series/sma.hpp"
#include "strategy/graph/time_series/numerical_helpers.hpp"
#include <cmath>
#include <stdexcept>

void validate(const SMAConfig& config) {
    if (config.window == 0) throw std::invalid_argument("SMA window must be positive");
}
SMAState::SMAState(const SMAConfig& config) : buffer((validate(config), config.window)) {}

namespace {
void rebuild(SMAState& state) {
    state.sum = 0;
    state.valid_count = 0;
    // Compensated reference summation uses no temporary storage.
    long double correction = 0;
    for (const auto value : state.buffer) {
        if (!value) continue;
        const long double adjusted = static_cast<long double>(*value) - correction;
        const long double next = state.sum + adjusted;
        correction = (next - state.sum) - adjusted;
        state.sum = next;
        ++state.valid_count;
    }
}
}
Observation update(SMAState& state, Observation input) {
    time_series_detail::validateInput(input);
    if (state.buffer.full()) {
        if (const auto old = state.buffer.oldest()) { state.sum -= *old; --state.valid_count; }
    }
    state.buffer.push(input);
    if (input) { state.sum += *input; ++state.valid_count; }
    if (!state.valid_count) state.sum = 0;
    if (!std::isfinite(state.sum) || time_series_detail::needsRebuild(state.updates_since_rebuild, state.buffer.capacity())) {
        rebuild(state);
        if (!std::isfinite(state.sum)) throw std::overflow_error("Non-finite SMA aggregate");
    }
    if (!state.buffer.full() || state.valid_count != state.buffer.capacity()) return std::nullopt;
    return time_series_detail::finiteDouble(state.sum / state.valid_count);
}
