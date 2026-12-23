#include "backtesting/backtest_engine.hpp"
#include "backtesting/batch/batch_validation.hpp"

#include <atomic>
#include <exception>
#include <future>
#include <new>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

namespace native_batch_detail {

template<typename Job>
CandidateResult executeCandidate(const Job& job, const BatchContext& context) {
    auto phase = BacktestErrorPhase::INITIALIZATION;
    try {
        auto strategy = job.makeStrategy();
        BacktestEngine engine{job.config};
        phase = BacktestErrorPhase::EXECUTION;
        auto result = engine.run(strategy, context.universe(), context.marketData(), job.execution_model);
        return CandidateResult::success(job.id, job.parameters, result.metrics());
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::exception& error) {
        return CandidateResult::failure(job.id, job.parameters, {phase, error.what()});
    } catch (...) {
        return CandidateResult::failure(job.id, job.parameters, {phase, "Unknown non-standard exception"});
    }
}

inline std::size_t validateConfig(const BatchConfig& config, std::size_t num_jobs) {
    // Also rejects unknown enums/zero limits for empty batches.
    const auto workers = resolveWorkerCount(config, num_jobs, std::thread::hardware_concurrency());
    if (num_jobs != 0 && config.backend == BatchBackend::PROCESS) {
        throw std::invalid_argument("Process backend is incompatible with native batch execution");
    }
    return workers;
}

struct AsyncLauncher {
    template<typename Worker>
    std::future<void> operator()(Worker worker) const {
        return std::async(std::launch::async, std::move(worker));
    }
};

// Internal launch seam allows deterministic startup-failure tests. The launcher
// must return a valid future owning the asynchronous invocation of its callable.
// All captures remain alive until every successfully started future is consumed.
template<typename Worker, typename Launcher>
void launchAndWait(std::size_t count, Worker& worker, std::atomic<bool>& stop_requested, Launcher&& launch) {
    std::vector<std::future<void>> futures;
    futures.reserve(count); // Any allocation failure here precedes worker startup.
    std::exception_ptr failure;
    auto guarded_worker = [&] {
        try {
            worker();
        } catch (...) {
            stop_requested.store(true, std::memory_order_relaxed);
            throw;
        }
    };
    try {
        for (std::size_t i = 0; i < count; ++i) {
            futures.push_back(launch(guarded_worker));
        }
    } catch (...) {
        failure = std::current_exception();
        stop_requested.store(true, std::memory_order_relaxed);
    }
    for (auto& future : futures) {
        try {
            future.get();
        } catch (...) {
            if (!failure) failure = std::current_exception();
            stop_requested.store(true, std::memory_order_relaxed);
        }
    }
    if (failure) std::rethrow_exception(failure);
}

} // namespace native_batch_detail

template<typename Job>
std::vector<CandidateResult> NativeBatchRunner::run(
    std::span<const Job> jobs,
    const BatchContext& context,
    const BatchConfig& config
) const {
    const auto num_workers = native_batch_detail::validateConfig(config, jobs.size());
    validateCandidateIds<Job>(jobs);
    if (jobs.empty()) return {};

    std::vector<std::optional<CandidateResult>> slots(jobs.size());
    std::atomic<std::size_t> next_job{0};
    std::atomic<bool> stop_requested{false};
    auto worker = [&] {
        while (!stop_requested.load(std::memory_order_relaxed)) {
            const auto index = next_job.fetch_add(1, std::memory_order_relaxed);
            if (index >= jobs.size()) break;
            slots[index].emplace(native_batch_detail::executeCandidate(jobs[index], context));
        }
    };
    if (num_workers == 1) {
        worker();
    } else {
        native_batch_detail::launchAndWait(num_workers, worker, stop_requested, native_batch_detail::AsyncLauncher{});
    }

    std::vector<CandidateResult> results;
    results.reserve(slots.size());
    for (auto& slot : slots) {
        if (!slot) throw std::logic_error("Batch completed without a result for every candidate");
        results.push_back(std::move(*slot));
    }
    return results;
}
