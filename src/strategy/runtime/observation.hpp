#pragma once

#include "strategy/graph/node_id.hpp"
#include <optional>

class GraphRuntimeState;
using Observation = std::optional<double>;

// Invalid observations are never read as numerical placeholder zeroes.
[[nodiscard]] Observation readObservation(NodeId node, const GraphRuntimeState& runtime);
void writeObservation(NodeId node, Observation observation, GraphRuntimeState& runtime);
