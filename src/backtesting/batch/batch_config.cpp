#include "backtesting/batch/batch_config.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

std::size_t resolveWorkerCount(
    const BatchConfig& config,
    std::size_t candidate_count,
    std::size_t available_concurrency
) {
    switch (config.backend) {
        case BatchBackend::AUTO:
        case BatchBackend::NATIVE:
        case BatchBackend::PROCESS:
            break;
        default:
            throw std::invalid_argument("Unknown batch backend");
    }
    if (config.max_workers && *config.max_workers == 0) {
        throw std::invalid_argument("Max. number of workers must be at least one");
    }
    const auto workers = config.max_workers.value_or(std::max(std::size_t{1}, available_concurrency));
    return std::min(candidate_count, workers);
}

BatchBackend resolveBatchBackend(
    BatchBackend requested,
    std::span<const StrategyKind> kinds
) {
    std::unordered_set<StrategyKind> dedups;
    for (const auto kind : kinds) {
    switch (kind) {
        case StrategyKind::NATIVE:
        case StrategyKind::GRAPH:
        case StrategyKind::PYTHON:
            dedups.insert(kind);
            break;

        default:
            throw std::invalid_argument("Unknown strategy kind");
    }
    }
    bool all_python = dedups.find(StrategyKind::PYTHON) != dedups.end() && dedups.size() == 1;
    bool all_native = dedups.find(StrategyKind::PYTHON) == dedups.end() && !dedups.empty();
    switch (requested) {
        case BatchBackend::AUTO:
            if (all_native) return BatchBackend::NATIVE;
            if (all_python) return BatchBackend::PROCESS;
            if (dedups.empty()) return BatchBackend::AUTO; 
            throw std::invalid_argument("Mixed strategies kinds cannot be resolved for parallel execution");
        case BatchBackend::NATIVE:
            if (all_native || dedups.empty()) return BatchBackend::NATIVE;
            if (all_python) {
                throw std::invalid_argument("Python strategies cannot be executed in native mode");
            }
            throw std::invalid_argument("Mixed strategies kinds cannot be resolved for parallel execution");
        case BatchBackend::PROCESS:
            if (all_python || dedups.empty()) return BatchBackend::PROCESS;
            if (all_native) {
                throw std::invalid_argument("Native strategies cannot be executed in process mode");
            }
            throw std::invalid_argument("Mixed strategies kinds cannot be resolved for parallel execution");
        default:
            throw std::invalid_argument("Unknown batch backend");
    }

}
