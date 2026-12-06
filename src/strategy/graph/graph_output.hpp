#pragma once

#include "strategy/graph/node_id.hpp"
#include "instrument/instrument_id.hpp"
#include <optional>
#include <vector>

// Output mappings are metadata, not computational nodes. Instrument resolution,
// complete universe coverage and numeric/bool type checking belong to the compiler.
enum class TargetKind {
    WEIGHTS,
    QUANTITIES
};

enum class EmissionMode {
    EVERY_BAR,
    ON_CHANGE
};

struct TargetOutput {
    InstrumentId instrument;
    NodeId value;
};

struct GraphOutputDefinition {
    TargetKind target_kind;
    std::vector<TargetOutput> targets;
    std::optional<NodeId> emit_when;
    // Declarative policy only: actual emission/warmup logic is evaluator work.
    EmissionMode emission_mode = EmissionMode::ON_CHANGE;
};

struct CompiledGraphOutput {
    TargetKind target_kind;

    // Position i enthält den Target-Node für InstrumentIndex{i}.
    std::vector<NodeId> targets_by_instrument;

    std::optional<NodeId> emit_when;
    EmissionMode emission_mode;
};
