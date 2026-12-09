#pragma once
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/time_series/ring_buffer.hpp"
#include "strategy/graph/time_series/time_series_config.hpp"

struct RollingStdState {
    explicit RollingStdState(const RollingStdConfig& config);
    RingBuffer<Observation> buffer;
    // mean is relative to origin, avoiding precision loss at large price levels.
    long double origin = 0;
    long double mean = 0;
    long double m2 = 0;
    std::size_t valid_count = 0;
    std::size_t ddof;
    std::size_t updates_since_rebuild = 0;
};
[[nodiscard]] Observation update(RollingStdState& state, Observation input);
