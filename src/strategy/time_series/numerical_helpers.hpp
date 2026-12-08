#pragma once
#include "strategy/runtime/observation.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>

namespace time_series_detail {
inline void validateInput(Observation input) {
    if (input && !std::isfinite(*input)) throw std::domain_error("Non-finite time-series input");
}
inline double finiteDouble(long double value) {
    const auto result = static_cast<double>(value);
    if (!std::isfinite(result)) throw std::overflow_error("Non-finite time-series result");
    return result;
}
// Rebase at most once per max(window,4096) updates: O(1) ordinary updates,
// O(window) recovery/rebase, O(1) amortized work with no temporary allocation.
inline bool needsRebuild(std::size_t& updates, std::size_t window) {
    if (++updates >= std::max<std::size_t>(window, 4096)) { updates = 0; return true; }
    return false;
}
}
