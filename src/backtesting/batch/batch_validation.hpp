#pragma once

#include "backtesting/batch/candidate_id.hpp"

#include <concepts>
#include <span>
#include <stdexcept>
#include <unordered_set>

template<typename Job>
concept CandidateJob = requires(const Job& job) {
    { job.id } -> std::same_as<const CandidateId&>;
};

// Only identity is validated here. Strategy initialization and its errors belong
// to the candidate execution phase; neither factories nor runtimes are touched.
template<CandidateJob Job>
void validateCandidateIds(std::span<const Job> jobs) {
    std::unordered_set<CandidateId> candidates;
    for (const auto& job : jobs) {
        if (!candidates.insert(job.id).second) {
            throw std::invalid_argument("Duplicate candidate ID: " + job.id.value());
        }
    }
}
