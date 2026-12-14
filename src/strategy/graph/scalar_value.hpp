#pragma once

#include <cstdint>
#include "strategy/observation.hpp"
#include <variant>

using ScalarValue = std::variant<double, std::int64_t, bool>;

enum class ScalarType {
    DOUBLE,
    INT64,
    BOOL
};

[[nodiscard]]
ScalarType scalarTypeOf(const ScalarValue& value);
