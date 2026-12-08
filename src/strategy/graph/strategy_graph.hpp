#pragma once

#include "strategy/graph/nodes.hpp"
#include "strategy/graph/node_id.hpp"
#include "strategy/graph/graph_output.hpp"
#include "strategy/graph/parameter_definition.hpp"
#include "strategy/graph/parameter_id.hpp"
#include <vector>
#include <span>
#include <cstddef>
#include <optional>

// Append-only, graph-local IDs are stable across insertions. References and
// spans into the storage may be invalidated by an insertion. Only existing
// nodes may be dependencies, so construction through this API cannot form cycles.
class StrategyGraph {
public:
    [[nodiscard]]
    NodeId add(Node node);

    [[nodiscard]] NodeId timeSeries(std::vector<NodeId> inputs, TimeSeriesConfig config);
    [[nodiscard]] NodeId lag(NodeId input, std::size_t periods = 1);
    [[nodiscard]] NodeId sma(NodeId input, std::size_t window);
    [[nodiscard]] NodeId rollingStd(NodeId input, std::size_t window, std::size_t ddof = 0);

    // Replaces output metadata only after complete validation. Failure leaves
    // any prior definition intact. A graph under construction may omit it.
    void setOutputDefinition(GraphOutputDefinition definition);

    [[nodiscard]]
    const std::optional<GraphOutputDefinition>& outputDefinition() const noexcept;

    // Append-only, graph-local parameter IDs are independent of NodeIds.
    // Names are nonempty and unique (case-sensitive). Failure preserves state.
    // Insertion may invalidate references and spans into parameter storage.
    [[nodiscard]]
    ParameterId addParameter(ParameterDefinition definition);

    [[nodiscard]]
    const ParameterDefinition& parameter(ParameterId id) const;

    [[nodiscard]]
    std::span<const ParameterDefinition> parameters() const noexcept;

    [[nodiscard]]
    const Node& node(NodeId id) const;

    [[nodiscard]]
    std::span<const Node> nodes() const noexcept;

    [[nodiscard]]
    std::size_t size() const noexcept;

private:
    std::vector<Node> nodes_;
    std::optional<GraphOutputDefinition> output_definition_;
    std::vector<ParameterDefinition> parameters_;
};
