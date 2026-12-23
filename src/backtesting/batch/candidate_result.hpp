#pragma once

#include "backtesting/batch/candidate_id.hpp"
#include "analytics/performance_metrics.hpp"
#include "strategy/graph/parameter_set.hpp"

#include <span>
#include <string>
#include <variant>
#include <vector>

enum class BacktestErrorPhase {
    INITIALIZATION,
    EXECUTION,
    METRICS
};

struct BacktestError {
    BacktestErrorPhase phase;
    std::string message;
};

enum class BacktestStatus {
    SUCCESS,
    FAILED
};

using CandidateOutput = std::variant<PerformanceMetrics, BacktestError>;

// Owns candidate metadata and exactly one outcome. Factories require an
// explicit outcome; zero-return metrics remain a perfectly valid success.
class CandidateResult {
public:
    [[nodiscard]] static CandidateResult success(
        CandidateId id, std::vector<ParameterOverride> parameters, PerformanceMetrics metrics);
    [[nodiscard]] static CandidateResult failure(
        CandidateId id, std::vector<ParameterOverride> parameters, BacktestError error);

    [[nodiscard]] const CandidateId& id() const noexcept;
    [[nodiscard]] std::span<const ParameterOverride> parameters() const noexcept;
    [[nodiscard]] BacktestStatus status() const noexcept;
    [[nodiscard]] const CandidateOutput& output() const noexcept;
    // Absent alternatives return nullptr; failures never expose default metrics.
    [[nodiscard]] const PerformanceMetrics* metrics() const noexcept;
    [[nodiscard]] const BacktestError* error() const noexcept;

private:
    CandidateResult(CandidateId id, std::vector<ParameterOverride> parameters, CandidateOutput output);

    CandidateId id_;
    std::vector<ParameterOverride> parameters_;
    CandidateOutput output_;
};
