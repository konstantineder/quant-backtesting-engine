#pragma once

#include "strategy/graph/compiled_nodes.hpp"
#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/parameter_definition.hpp"
#include "strategy/graph/graph_output.hpp"
#include <vector>
#include <span>

class CompiledStrategyGraph {
public:
    // Owns a snapshot of the definition and universe ordering. No source
    // graph, universe or registry needs to outlive this plan.
    [[nodiscard]]
    std::span<const CompiledNode> nodes() const noexcept;
    [[nodiscard]]
    std::span<const ScalarType> types() const noexcept;
    [[nodiscard]]
    std::span<const ParameterDefinition> parameters() const noexcept;
    [[nodiscard]]
    const CompiledGraphOutput& output() const noexcept;
    [[nodiscard]]
    std::span<const InstrumentId> instrumentIds() const noexcept;
    [[nodiscard]] const TimeSeriesStateLayout& stateLayout() const noexcept;
    [[nodiscard]] std::span<const std::size_t> requiredHistory() const noexcept;
    [[nodiscard]] std::size_t outputRequiredHistory() const noexcept;

private:
    friend class GraphCompiler;

    CompiledStrategyGraph(
        std::vector<CompiledNode> nodes,
        std::vector<ScalarType> types,
        std::vector<ParameterDefinition> parameters,
        CompiledGraphOutput output,
        std::vector<InstrumentId> instrument_ids,
        TimeSeriesStateLayout state_layout,
        std::vector<std::size_t> required_history,
        std::size_t output_required_history
    );

    std::vector<CompiledNode> nodes_;
    std::vector<ScalarType> types_;
    std::vector<ParameterDefinition> parameters_;
    CompiledGraphOutput output_;
    std::vector<InstrumentId> instrument_ids_;
    TimeSeriesStateLayout state_layout_;
    std::vector<std::size_t> required_history_;
    std::size_t output_required_history_;
};
