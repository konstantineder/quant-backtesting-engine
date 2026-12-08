#pragma once

#include "strategy/graph/parameter_id.hpp"
#include "strategy/graph/scalar_value.hpp"

#include <span>
#include <string>
#include <vector>

class CompiledStrategyGraph;

struct ParameterOverride {
    std::string name;
    ScalarValue value;
};

// Owns the resolved values for one run, in ParameterId order. Names are
// resolved and types validated once during construction. No reference to
// the compiled graph or overrides is retained.
class ParameterSet {
public:
    explicit ParameterSet(
        const CompiledStrategyGraph& graph,
        std::span<const ParameterOverride> overrides = {}
    );

    [[nodiscard]]
    const ScalarValue& value(ParameterId id) const;

    [[nodiscard]]
    std::span<const ScalarValue> values() const noexcept;

private:
    std::vector<ScalarValue> values_;
};
