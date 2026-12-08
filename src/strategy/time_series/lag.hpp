#pragma once
#include "strategy/runtime/observation.hpp"
#include "strategy/time_series/ring_buffer.hpp"
#include "strategy/time_series/time_series_config.hpp"

struct LagState {
    explicit LagState(const LagConfig& config);
    RingBuffer<Observation> buffer;
};
[[nodiscard]] Observation update(LagState& state, Observation input);
