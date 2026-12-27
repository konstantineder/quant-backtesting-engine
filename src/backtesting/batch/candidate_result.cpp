#include "backtesting/batch/candidate_result.hpp"

#include <utility>

CandidateResult::CandidateResult(
    CandidateId id,
    std::vector<ParameterOverride> parameters,
    CandidateOutput output
) : id_(std::move(id)), parameters_(std::move(parameters)), output_(std::move(output)) {}

CandidateResult CandidateResult::success(
    CandidateId id,
    std::vector<ParameterOverride> parameters,
    PerformanceMetrics metrics
) {
    return CandidateResult{std::move(id), std::move(parameters), std::move(metrics)};
}

CandidateResult CandidateResult::failure(
    CandidateId id,
    std::vector<ParameterOverride> parameters,
    BacktestError error
) {
    return CandidateResult{std::move(id), std::move(parameters), std::move(error)};
}

const CandidateId& CandidateResult::id() const noexcept { return id_; }

std::span<const ParameterOverride> CandidateResult::parameters() const noexcept { return parameters_; }

BacktestStatus CandidateResult::status() const noexcept {
    return std::holds_alternative<PerformanceMetrics>(output_)
        ? BacktestStatus::SUCCESS : BacktestStatus::FAILED;
}

const CandidateOutput& CandidateResult::output() const noexcept { return output_; }

const PerformanceMetrics* CandidateResult::metrics() const noexcept {
    return std::get_if<PerformanceMetrics>(&output_);
}

const BacktestError* CandidateResult::error() const noexcept {
    return std::get_if<BacktestError>(&output_);
}
