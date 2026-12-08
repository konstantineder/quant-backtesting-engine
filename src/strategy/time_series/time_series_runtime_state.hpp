#pragma once
#include "strategy/time_series/lag.hpp"
#include "strategy/time_series/sma.hpp"
#include "strategy/time_series/rolling_std.hpp"
#include "strategy/time_series/time_series_state_layout.hpp"

struct TimeSeriesRuntimeState {
    explicit TimeSeriesRuntimeState(const TimeSeriesStateLayout& layout);
    std::vector<LagState> lag_states;
    std::vector<SMAState> sma_states;
    std::vector<RollingStdState> rolling_std_states;
};
