#pragma once

#include "strategy/graph/scalar_value.hpp"
#include <string>

// The active ScalarValue alternative defines the parameter's type.
struct ParameterDefinition {
    std::string name;
    ScalarValue default_value;
};
