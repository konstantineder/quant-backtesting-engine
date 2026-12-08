#pragma once
#include "strategy/graph/compiled_nodes.hpp"
#include <span>

void validateTimeSeriesDefinition(const TimeSeriesNode& node);
ScalarType timeSeriesType(const TimeSeriesNode& node, std::span<const ScalarType> types, NodeId id);
CompiledNode compileTimeSeries(const TimeSeriesNode& node, TimeSeriesStateLayout& layout);
std::size_t timeSeriesHistory(const TimeSeriesNode& node, std::span<const std::size_t> history, NodeId id);
