#pragma once

#include "backtesting/batch/batch_config.hpp"
#include "backtesting/batch/batch_context.hpp"
#include "backtesting/batch/candidate_result.hpp"

#include <vector>
#include <span>

// Synchronous batch API: all started workers are joined before return/throw.
// Inputs/jobs must remain unchanged and alive for the complete invocation.
// Results contain metrics/metadata; full result retention is a later extension.
class NativeBatchRunner {
public:
    template<typename Job>
    [[nodiscard]]
    std::vector<CandidateResult> run(
        std::span<const Job> jobs,
        const BatchContext& context,
        const BatchConfig& config = {}
    ) const;
};

#include "backtesting/batch/native_batch_runner.tpp"
