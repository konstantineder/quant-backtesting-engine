#pragma once

#include <cstddef>
#include <optional>
#include <span>

enum class BatchBackend {
    AUTO,
    NATIVE,
    PROCESS
};

enum class StrategyKind {
    NATIVE,
    GRAPH,
    PYTHON
};

struct BatchConfig {
    BatchBackend backend = BatchBackend::AUTO;
    std::optional<std::size_t> max_workers;
};

// Validate even empty batches. Unknown hardware concurrency falls back to one;
// an explicit worker limit takes precedence over the supplied hardware count.
[[nodiscard]] std::size_t resolveWorkerCount(
    const BatchConfig& config,
    std::size_t candidate_count,
    std::size_t available_concurrency
);

// Compatibility only; empty batches preserve the requested setting.
[[nodiscard]] BatchBackend resolveBatchBackend(
    BatchBackend requested,
    std::span<const StrategyKind> kinds
);
