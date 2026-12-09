#pragma once
#include "strategy/graph/time_series/time_series_config.hpp"
#include <vector>

using StateIndex = std::size_t;
// Immutable after compilation; indices are local to the corresponding pool.
struct TimeSeriesStateLayout {
    std::vector<LagConfig> lag_states;
    std::vector<SMAConfig> sma_states;
    std::vector<RollingStdConfig> rolling_std_states;
    bool empty() const noexcept {
        return lag_states.empty() && sma_states.empty() && rolling_std_states.empty();
    }
};
