#pragma once

#include <cstdint>
#include <optional>
#include <variant>

using ScalarValue = std::variant<double, std::int64_t, bool>;

// A numeric time-series sample; nullopt represents an unavailable observation.
using Observation = std::optional<double>;

enum class ScalarType {
    DOUBLE,
    INT64,
    BOOL
};

[[nodiscard]]
ScalarType scalarTypeOf(const ScalarValue& value);
