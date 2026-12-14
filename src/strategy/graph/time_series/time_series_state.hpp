#pragma once
#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/ema.hpp"
#include "strategy/indicators/rolling_std.hpp"
#include <variant>

// Supported graph states; indicator classes remain independent of this variant.
using TimeSeriesState = std::variant<indicators::Lag, indicators::SMA, indicators::EMA, indicators::RollingStd>;
