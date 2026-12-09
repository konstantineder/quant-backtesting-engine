#include "strategy/graph/time_series/rolling_std.hpp"
#include "strategy/graph/time_series/numerical_helpers.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

void validate(const RollingStdConfig& config) {
    if (config.window == 0 || config.ddof >= config.window) {
        throw std::invalid_argument("RollingStd requires window > 0 and ddof < window");
    }
}
RollingStdState::RollingStdState(const RollingStdConfig& config)
    : buffer((validate(config), config.window)), ddof(config.ddof) {}

namespace {
void rebuild(RollingStdState& state) {
    // Offset-based two-pass reference avoids summing large absolute levels.
    state.valid_count = 0;
    long double origin = 0, differences = 0;
    for (const auto value : state.buffer) {
        if (!value) continue;
        if (!state.valid_count) origin = *value;
        differences += static_cast<long double>(*value) - origin;
        ++state.valid_count;
    }
    state.origin = state.valid_count ? origin : 0;
    state.mean = state.valid_count ? differences / state.valid_count : 0;
    state.m2 = 0;
    for (const auto value : state.buffer) {
        if (value) {
            const long double delta = (static_cast<long double>(*value) - state.origin) - state.mean;
            state.m2 += delta * delta;
        }
    }
}
}
Observation update(RollingStdState& state, Observation input) {
    time_series_detail::validateInput(input);
    const long double previous_m2 = state.m2;
    if (state.buffer.full()) {
        if (const auto old = state.buffer.oldest()) {
            if (state.valid_count == 1) { state.valid_count = 0; state.origin = 0; state.mean = 0; state.m2 = 0; }
            else {
                const long double delta = (static_cast<long double>(*old) - state.origin) - state.mean;
                const long double next_mean = state.mean - delta / (state.valid_count - 1);
                state.m2 -= delta * ((static_cast<long double>(*old) - state.origin) - next_mean);
                state.mean = next_mean;
                --state.valid_count;
            }
        }
    }
    state.buffer.push(input);
    if (input) {
        if (!state.valid_count) state.origin = *input;
        const long double centered = static_cast<long double>(*input) - state.origin;
        const long double delta = centered - state.mean;
        ++state.valid_count;
        state.mean += delta / state.valid_count;
        state.m2 += delta * (centered - state.mean);
    }
    // Tolerance depends on the central moment, never on mean^2 (large offsets).
    const auto tolerance = 64 * std::numeric_limits<long double>::epsilon() *
                           std::max<long double>(1, std::abs(previous_m2));
    // When the final nonconstant observation leaves, cancellation can leave
    // a tiny moment of either sign (or zero). Recompute on this transition
    // to distinguish a constant window from a genuine small variance.
    // Already constant/tiny-variance windows do not trigger this rebuild.
    const bool cancellation = std::isfinite(state.m2) && std::abs(state.m2) <= tolerance &&
                              previous_m2 > tolerance;
    if (std::isfinite(state.m2) && state.m2 < 0 && state.m2 >= -tolerance) state.m2 = 0;
    if (cancellation || !std::isfinite(state.mean) || !std::isfinite(state.m2) || state.m2 < 0 ||
        time_series_detail::needsRebuild(state.updates_since_rebuild, state.buffer.capacity())) {
        rebuild(state);
        if (!std::isfinite(state.mean) || !std::isfinite(state.m2) || state.m2 < 0) {
            throw std::overflow_error("Invalid RollingStd aggregate after recovery");
        }
    }
    if (!state.buffer.full() || state.valid_count != state.buffer.capacity()) return std::nullopt;
    return time_series_detail::finiteDouble(std::sqrt(state.m2 / (state.valid_count - state.ddof)));
}
