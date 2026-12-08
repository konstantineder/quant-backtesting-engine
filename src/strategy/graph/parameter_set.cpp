#include "strategy/graph/parameter_set.hpp"
#include "strategy/graph/compiled_strategy_graph.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

ParameterSet::ParameterSet(
    const CompiledStrategyGraph& graph,
    std::span<const ParameterOverride> overrides
) {
    const auto definitions = graph.parameters();
    values_.reserve(definitions.size());
    for (const auto& definition : definitions) {
        values_.push_back(definition.default_value);
    }

    if (overrides.empty()) {
        return;
    }

    // These views refer to the graph only for the lifetime of this constructor.
    std::unordered_map<std::string_view, std::size_t> index_by_name;
    index_by_name.reserve(definitions.size());
    for (std::size_t index = 0; index < definitions.size(); ++index) {
        index_by_name.emplace(definitions[index].name, index);
    }

    std::vector<bool> assigned(definitions.size(), false);
    for (const auto& override : overrides) {
        const auto found = index_by_name.find(override.name);
        if (found == index_by_name.end()) {
            throw std::invalid_argument("Unknown parameter override: " + override.name);
        }
        const auto index = found->second;
        if (assigned[index]) {
            throw std::invalid_argument("Duplicate parameter override: " + override.name);
        }
        if (scalarTypeOf(override.value) != scalarTypeOf(definitions[index].default_value)) {
            throw std::invalid_argument("Parameter override type does not match default: " + override.name);
        }
        if (const auto* number = std::get_if<double>(&override.value);
            number && !std::isfinite(*number)) {
            throw std::invalid_argument("Parameter override must be finite: " + override.name);
        }
        values_[index] = override.value;
        assigned[index] = true;
    }
}

const ScalarValue& ParameterSet::value(ParameterId id) const {
    if (id.value() >= values_.size()) {
        throw std::out_of_range("ParameterId out of range: " + std::to_string(id.value()));
    }
    return values_[id.value()];
}

std::span<const ScalarValue> ParameterSet::values() const noexcept {
    return std::span<const ScalarValue>(values_);
}
