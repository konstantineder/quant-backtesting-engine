#pragma once

#include <optional>

// An unavailable observation occupies a position in the time series.
using Observation = std::optional<double>;
