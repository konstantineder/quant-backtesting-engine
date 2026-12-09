#pragma once

#include "strategy/dsl/expression.hpp"
#include "strategy/graph/strategy_graph.hpp"
#include <utility>
#include <vector>

namespace strategy::dsl {

class GraphBuilder {
public:
    GraphBuilder();
    GraphBuilder(const GraphBuilder&) = delete;
    GraphBuilder& operator=(const GraphBuilder&) = delete;
    GraphBuilder(GraphBuilder&&) noexcept;
    GraphBuilder& operator=(GraphBuilder&&) noexcept;

    [[nodiscard]] Expression constant(ScalarValue value);
    [[nodiscard]] Expression parameter(ParameterDefinition definition);
    [[nodiscard]] Expression close(InstrumentId instrument);

    // Validates expression ownership before replacing output metadata.
    void setOutput(
        std::vector<std::pair<InstrumentId, Expression>> targets,
        std::optional<Expression> emit_when = std::nullopt,
        TargetKind kind = TargetKind::WEIGHTS,
        EmissionMode mode = EmissionMode::ON_CHANGE
    );

    // Borrowed access for output definition and compilation. Do not replace
    // or move out the graph while Expression handles refer to its nodes.
    [[nodiscard]] StrategyGraph& graph();
    [[nodiscard]] const StrategyGraph& graph() const;

private:
    std::shared_ptr<detail::GraphBuildState> state_;
};

} // namespace strategy::dsl
