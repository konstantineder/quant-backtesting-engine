#pragma once
#include "strategy/runtime/observation.hpp"
#include "strategy/time_series/ring_buffer.hpp"
#include "strategy/time_series/time_series_config.hpp"

struct SMAState {
    explicit SMAState(const SMAConfig& config);
    RingBuffer<Observation> buffer;
    long double sum = 0;
    std::size_t valid_count = 0;
    std::size_t updates_since_rebuild = 0;
};
[[nodiscard]] Observation update(SMAState& state, Observation input);
