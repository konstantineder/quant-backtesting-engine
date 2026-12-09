#include "strategy/dsl/graph_builder.hpp"
#include "strategy/dsl/graph_build_state.hpp"
#include "strategy/dsl/expression_access.hpp"

#include <stdexcept>
#include <utility>

namespace strategy::dsl {

GraphBuilder::GraphBuilder() : state_(std::make_shared<detail::GraphBuildState>()) {}
GraphBuilder::GraphBuilder(GraphBuilder&&) noexcept = default;
GraphBuilder& GraphBuilder::operator=(GraphBuilder&&) noexcept = default;

Expression GraphBuilder::constant(ScalarValue value) {
    const auto node = graph().add(ConstantNode{std::move(value)});
    return Expression{state_, node};
}

Expression GraphBuilder::parameter(ParameterDefinition definition) {
    const auto id = graph().addParameter(std::move(definition));
    const auto node = graph().add(ParameterNode{id});
    return Expression{state_, node};
}

Expression GraphBuilder::close(InstrumentId instrument) {
    const auto node = graph().add(MarketDataNode{std::move(instrument), MarketDataField::CLOSE});
    return Expression{state_, node};
}

void GraphBuilder::setOutput(
    std::vector<std::pair<InstrumentId, Expression>> targets,
    std::optional<Expression> emit_when, TargetKind kind, EmissionMode mode
) {
    auto& storage = graph();
    const auto requireOwner = [&](const Expression& expression) {
        if (detail::ExpressionAccess::state(expression).get() != state_.get()) {
            throw std::invalid_argument("Output expression belongs to a different graph builder");
        }
    };
    for (const auto& target : targets) requireOwner(target.second);
    if (emit_when) requireOwner(*emit_when);
    GraphOutputDefinition output{kind, {}, std::nullopt, mode};
    for (const auto& [instrument, expression] : targets) {
        output.targets.push_back({instrument, expression.nodeId()});
    }
    if (emit_when) output.emit_when = emit_when->nodeId();
    storage.setOutputDefinition(std::move(output));
}

StrategyGraph& GraphBuilder::graph() {
    return const_cast<StrategyGraph&>(std::as_const(*this).graph());
}

const StrategyGraph& GraphBuilder::graph() const {
    if (!state_) throw std::logic_error("GraphBuilder has been moved from");
    return state_->graph;
}

} // namespace strategy::dsl
