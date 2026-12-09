#include "strategy/graph/time_series/time_series_runtime_state.hpp"

TimeSeriesRuntimeState::TimeSeriesRuntimeState(const TimeSeriesStateLayout& layout) {
    lag_states.reserve(layout.lag_states.size());
    sma_states.reserve(layout.sma_states.size());
    rolling_std_states.reserve(layout.rolling_std_states.size());
    for (const auto& config : layout.lag_states) lag_states.emplace_back(config);
    for (const auto& config : layout.sma_states) sma_states.emplace_back(config);
    for (const auto& config : layout.rolling_std_states) rolling_std_states.emplace_back(config);
}
