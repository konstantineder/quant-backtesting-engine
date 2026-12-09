#pragma once
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/time_series/ring_buffer.hpp"
#include "strategy/graph/time_series/time_series_config.hpp"

struct SMAState {
    explicit SMAState(const SMAConfig& config);
    RingBuffer<Observation> buffer;
    long double sum = 0;
    std::size_t valid_count = 0;
    std::size_t updates_since_rebuild = 0;
};
[[nodiscard]] Observation update(SMAState& state, Observation input);
