#include "strategy/graph_strategy.hpp"
#include "strategy/strategy_policy.hpp"

#include <type_traits>
#include <utility>
#include <vector>

namespace {

bool sameTarget(const PortfolioTarget& left, const PortfolioTarget& right) {
    return std::visit([&](const auto& values) {
        using T = std::decay_t<decltype(values)>;
        const auto* other = std::get_if<T>(&right);
        if (!other || values.size() != other->size()) {
            return false;
        }
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (values[i] != (*other)[i]) {
                return false;
            }
        }
        return true;
    }, left);
}

} // namespace

static_assert(StrategyPolicy<GraphStrategy>);

GraphStrategy::GraphStrategy(
    std::shared_ptr<const CompiledStrategyGraph> graph,
    std::span<const ParameterOverride> overrides
) : graph_(std::move(graph)), runtime_(graph_, overrides) {}

GraphStrategy GraphStrategy::freshInstance() const {
    std::vector<ParameterOverride> overrides;
    const auto definitions = graph_->parameters();
    overrides.reserve(definitions.size());
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        overrides.push_back({definitions[i].name, runtime_.parameters().value(ParameterId{i})});
    }
    return GraphStrategy{graph_, overrides};
}

StrategyDecision GraphStrategy::onBar(const StrategyContext& context) {
    // Evaluate eagerly even when emission is suppressed. A numerical failure
    // must not change the last successfully emitted target.
    const auto values = evaluator_.evaluate(context, runtime_);
    const auto& output = graph_->output();
    if (output.emit_when &&
        (!runtime_.isValid(*output.emit_when) || !std::get<bool>(values[output.emit_when->value()]))) {
        return std::nullopt;
    }
    for (const auto target : output.targets_by_instrument) {
        if (!runtime_.isValid(target)) return std::nullopt;
    }

    std::vector<double> target_values;
    target_values.reserve(output.targets_by_instrument.size());
    for (const auto target : output.targets_by_instrument) {
        const auto& value = values[target.value()];
        target_values.push_back(std::holds_alternative<double>(value)
            ? std::get<double>(value)
            : static_cast<double>(std::get<std::int64_t>(value)));
    }

    PortfolioTarget current_target = output.target_kind == TargetKind::WEIGHTS
        ? PortfolioTarget{TargetWeights{std::move(target_values)}}
        : PortfolioTarget{TargetQuantities{std::move(target_values)}};

    if (output.emission_mode == EmissionMode::ON_CHANGE &&
        previous_emitted_target_ && sameTarget(*previous_emitted_target_, current_target)) {
        return std::nullopt;
    }
    previous_emitted_target_ = current_target;
    return StrategyDecision{std::move(current_target)};
}
