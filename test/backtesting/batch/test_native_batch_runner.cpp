#include "backtesting/batch/native_batch_runner.hpp"
#include "batch_test_helpers.hpp"
#include "strategy/sma_crossover_strategy.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>

namespace {
using namespace std::chrono_literals;

void expectMetrics(const CandidateResult& candidate, const PerformanceMetrics& expected) {
    ASSERT_EQ(candidate.status(), BacktestStatus::SUCCESS);
    EXPECT_EQ(candidate.error(), nullptr);
    ASSERT_NE(candidate.metrics(), nullptr);
    const auto& actual = *candidate.metrics();
    EXPECT_DOUBLE_EQ(actual.total_return, expected.total_return);
    EXPECT_DOUBLE_EQ(actual.max_drawdown, expected.max_drawdown);
    EXPECT_DOUBLE_EQ(actual.volatility, expected.volatility);
    EXPECT_DOUBLE_EQ(actual.sharpe_ratio, expected.sharpe_ratio);
    EXPECT_EQ(actual.num_bars, expected.num_bars);
    EXPECT_EQ(actual.annual_return, expected.annual_return);
}

class NativeBatchRunnerTest : public ::testing::Test {
protected:
    HistoricalMarketData data_ = batch_test::data();
    InstrumentRegistry registry_ = batch_test::registry();
    InstrumentUniverse universe_ = InstrumentUniverse::fromInstrumentIds(data_.instrumentIds(), registry_);
    BatchContext context_{std::cref(data_), std::cref(universe_)};
    NativeBatchRunner runner_;

    std::vector<GraphBacktestJob> graphJobs(std::size_t count) {
        std::vector<GraphBacktestJob> jobs;
        auto plan = batch_test::plan(universe_);
        for (std::size_t i = 0; i < count; ++i) {
            GraphBacktestJob job{CandidateId{"graph-" + std::to_string(i)}, plan,
                                {{"weight", .05 * (i + 1)}}};
            job.config.initial_cash = 1000. + i;
            job.execution_model = BatchExecutionModel{FixedBpsSlippage{2.}, ProportionalCommission{1.}};
            jobs.push_back(std::move(job));
        }
        return jobs;
    }
};

struct ThrowingStrategy {
    int behavior;
    StrategyDecision onBar(const StrategyContext& context) {
        if (behavior == 3) throw std::runtime_error("execution failed");
        if (behavior == 4) throw 42;
        if (behavior == 6) throw std::bad_alloc{};
        if (context.currentIndex() == 0) return PortfolioTarget{TargetWeights{.5}};
        return std::nullopt;
    }
};
struct ThrowingFactory {
    int behavior = 0;
    std::atomic<int>* calls = nullptr;
    ThrowingStrategy operator()() const {
        if (calls) ++*calls;
        if (behavior == 1) throw std::runtime_error("initialization failed");
        if (behavior == 2) throw 41;
        if (behavior == 5) throw std::bad_alloc{};
        return {behavior};
    }
};
using FailureJob = NativeBacktestJob<ThrowingFactory>;

TEST_F(NativeBatchRunnerTest, ParallelGraphResultsMatchSerialAndDirectEngineInInputOrder) {
    const auto jobs = graphJobs(12);
    const auto serial = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_, {BatchBackend::NATIVE, 1});
    for (int repeat = 0; repeat < 3; ++repeat) {
        const auto parallel = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_, {BatchBackend::AUTO, 3});
        ASSERT_EQ(parallel.size(), jobs.size());
        for (std::size_t i = 0; i < jobs.size(); ++i) {
            EXPECT_EQ(parallel[i].id(), jobs[i].id);
            ASSERT_EQ(parallel[i].parameters().size(), 1u);
            EXPECT_EQ(parallel[i].parameters()[0].name, "weight");
            EXPECT_EQ(parallel[i].parameters()[0].value, jobs[i].parameters[0].value);
            expectMetrics(parallel[i], *serial[i].metrics());
            auto strategy = jobs[i].makeStrategy();
            const auto direct = BacktestEngine{jobs[i].config}.run(strategy, universe_, data_, jobs[i].execution_model);
            expectMetrics(parallel[i], direct.metrics());
        }
    }
}

TEST_F(NativeBatchRunnerTest, InvalidGraphCandidatesDoNotPoisonTheSharedPlan) {
    auto jobs = graphJobs(3);
    jobs[0].parameters = {{"unknown", .5}};
    jobs[1].graph.reset();
    const auto results = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_, {BatchBackend::NATIVE, 2});
    ASSERT_EQ(results.size(), 3u);
    for (std::size_t i = 0; i < 2; ++i) {
        EXPECT_EQ(results[i].status(), BacktestStatus::FAILED);
        ASSERT_NE(results[i].error(), nullptr);
        EXPECT_EQ(results[i].error()->phase, BacktestErrorPhase::INITIALIZATION);
    }
    EXPECT_EQ(results[2].status(), BacktestStatus::SUCCESS);
    jobs[0].parameters = {{"weight", .5}};
    jobs[1].graph = jobs[2].graph;
    const auto corrected = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_, {BatchBackend::NATIVE, 2});
    for (const auto& result : corrected) EXPECT_EQ(result.status(), BacktestStatus::SUCCESS);
}

TEST_F(NativeBatchRunnerTest, NativeStatefulStrategiesAreFreshForEveryRun) {
    const auto factory = [] { return StatefulSmaCrossoverStrategy{0, 1, 2}; };
    using Job = NativeBacktestJob<decltype(factory)>;
    const std::vector<Job> jobs{{CandidateId{"a"}, factory}, {CandidateId{"b"}, factory}};
    const auto serial = runner_.run(std::span<const Job>{jobs}, context_, {BatchBackend::AUTO, 1});
    for (int repeat = 0; repeat < 2; ++repeat) {
        const auto parallel = runner_.run(std::span<const Job>{jobs}, context_, {BatchBackend::NATIVE, 2});
        ASSERT_EQ(parallel.size(), 2u);
        expectMetrics(parallel[0], *serial[0].metrics());
        expectMetrics(parallel[1], *serial[1].metrics());
    }
}

TEST_F(NativeBatchRunnerTest, CandidateFailuresPreserveIdentityPhaseAndDoNotAbortOtherJobs) {
    std::vector<FailureJob> jobs;
    for (int behavior = 0; behavior <= 4; ++behavior) {
        jobs.push_back({CandidateId{"candidate-" + std::to_string(behavior)}, ThrowingFactory{behavior}});
    }
    jobs.push_back({CandidateId{"bad-config"}, ThrowingFactory{}});
    jobs.back().config.initial_cash = -1.;
    jobs.push_back({CandidateId{"last-success"}, ThrowingFactory{}});
    for (const std::size_t workers : {1u, 3u}) {
        const auto results = runner_.run(std::span<const FailureJob>{jobs}, context_, {BatchBackend::NATIVE, workers});
        ASSERT_EQ(results.size(), jobs.size());
        EXPECT_EQ(results[0].status(), BacktestStatus::SUCCESS);
        EXPECT_EQ(results.back().status(), BacktestStatus::SUCCESS);
        for (std::size_t i = 1; i < 6; ++i) {
            EXPECT_EQ(results[i].id(), jobs[i].id);
            EXPECT_EQ(results[i].status(), BacktestStatus::FAILED);
            EXPECT_EQ(results[i].metrics(), nullptr);
            ASSERT_NE(results[i].error(), nullptr);
            const auto phase = (i == 3 || i == 4) ? BacktestErrorPhase::EXECUTION : BacktestErrorPhase::INITIALIZATION;
            EXPECT_EQ(results[i].error()->phase, phase);
            EXPECT_FALSE(results[i].error()->message.empty());
        }
        EXPECT_EQ(results[1].error()->message, "initialization failed");
        EXPECT_EQ(results[3].error()->message, "execution failed");
        EXPECT_EQ(results[2].error()->message, "Unknown non-standard exception");
        EXPECT_EQ(results[4].error()->message, "Unknown non-standard exception");
    }
}

TEST_F(NativeBatchRunnerTest, BadAllocRemainsFatalForInitializationAndExecution) {
    for (const int behavior : {5, 6}) {
        const std::vector<FailureJob> jobs{{CandidateId{"fatal"}, ThrowingFactory{behavior}},
                                         {CandidateId{"other"}, ThrowingFactory{}}};
        for (const std::size_t workers : {1u, 2u}) {
            EXPECT_THROW((void)runner_.run(std::span<const FailureJob>{jobs}, context_,
                         {BatchBackend::AUTO, workers}), std::bad_alloc);
        }
    }
}

TEST_F(NativeBatchRunnerTest, InvalidBatchesFailBeforeFactoriesRun) {
    std::atomic<int> calls{0};
    std::vector<FailureJob> jobs{{CandidateId{"a"}, ThrowingFactory{0, &calls}}};
    for (const auto config : {BatchConfig{BatchBackend::AUTO, 0}, BatchConfig{BatchBackend::PROCESS, 1},
                              BatchConfig{static_cast<BatchBackend>(99), 1}}) {
        EXPECT_THROW((void)runner_.run(std::span<const FailureJob>{jobs}, context_, config), std::invalid_argument);
    }
    jobs.push_back({CandidateId{"a"}, ThrowingFactory{0, &calls}});
    EXPECT_THROW((void)runner_.run(std::span<const FailureJob>{jobs}, context_), std::invalid_argument);
    EXPECT_EQ(calls.load(), 0);
}

TEST_F(NativeBatchRunnerTest, EmptyBatchesPreserveAllValidBackendsButRejectInvalidConfig) {
    for (const auto backend : {BatchBackend::AUTO, BatchBackend::NATIVE, BatchBackend::PROCESS}) {
        EXPECT_TRUE(runner_.run(std::span<const FailureJob>{}, context_, {backend, 2}).empty());
        EXPECT_THROW((void)runner_.run(std::span<const FailureJob>{}, context_, {backend, 0}), std::invalid_argument);
    }
    EXPECT_THROW((void)runner_.run(std::span<const FailureJob>{}, context_,
                 {static_cast<BatchBackend>(99), 2}), std::invalid_argument);
}

TEST_F(NativeBatchRunnerTest, SingleWorkerRunsOnCallerThread) {
    const auto caller = std::this_thread::get_id();
    std::vector<std::thread::id> threads;
    std::mutex threads_mutex;
    const auto factory = [&] {
        std::lock_guard lock{threads_mutex};
        threads.push_back(std::this_thread::get_id());
        return StatefulSmaCrossoverStrategy{0, 1, 2};
    };
    using Job = NativeBacktestJob<decltype(factory)>;
    const std::vector<Job> jobs{{CandidateId{"one"}, factory}, {CandidateId{"two"}, factory}};
    const auto result = runner_.run(std::span<const Job>{jobs}, context_, {BatchBackend::AUTO, 1});
    ASSERT_EQ(result.size(), 2u);
    ASSERT_EQ(threads.size(), 2u);
    EXPECT_EQ(threads[0], caller);
    EXPECT_EQ(threads[1], caller);
}

struct CompletionOrder {
    std::mutex mutex;
    std::condition_variable cv;
    bool fast_finished = false;
    std::vector<int> order;
};
struct OrderedStrategy {
    bool slow;
    std::shared_ptr<CompletionOrder> completion;
    StrategyDecision onBar(const StrategyContext& context) {
        std::unique_lock lock{completion->mutex};
        if (slow && context.currentIndex() == 0) {
            if (!completion->cv.wait_for(lock, 2s, [&] { return completion->fast_finished; })) {
                throw std::runtime_error("fast candidate did not finish its bars");
            }
        }
        if (context.currentIndex() == 5) {
            completion->order.push_back(slow ? 0 : 1);
            if (!slow) {
                completion->fast_finished = true;
                completion->cv.notify_all();
            }
        }
        return std::nullopt;
    }
};
struct OrderedFactory {
    bool slow;
    std::shared_ptr<CompletionOrder> completion;
    OrderedStrategy operator()() const { return {slow, completion}; }
};

TEST_F(NativeBatchRunnerTest, InputOrderSurvivesReversedSimulationCompletion) {
    auto completion = std::make_shared<CompletionOrder>();
    using Job = NativeBacktestJob<OrderedFactory>;
    const std::vector<Job> jobs{{CandidateId{"slow-first"}, OrderedFactory{true, completion}},
                               {CandidateId{"fast-second"}, OrderedFactory{false, completion}}};
    const auto result = runner_.run(std::span<const Job>{jobs}, context_, {BatchBackend::NATIVE, 2});
    ASSERT_EQ(result.size(), 2u);
    EXPECT_EQ(result[0].status(), BacktestStatus::SUCCESS);
    EXPECT_EQ(result[1].status(), BacktestStatus::SUCCESS);
    EXPECT_EQ(completion->order, (std::vector<int>{1, 0}));
    EXPECT_EQ(result[0].id(), jobs[0].id);
    EXPECT_EQ(result[1].id(), jobs[1].id);
}

struct Probe {
    std::mutex mutex;
    std::condition_variable cv;
    int active = 0;
    int peak = 0;
    int entered = 0;
};
struct Lease {
    std::shared_ptr<Probe> probe;
    explicit Lease(std::shared_ptr<Probe> value) : probe(std::move(value)) {
        std::lock_guard lock{probe->mutex};
        ++probe->active;
        ++probe->entered;
        probe->peak = std::max(probe->peak, probe->active);
        probe->cv.notify_all();
    }
    ~Lease() {
        std::lock_guard lock{probe->mutex};
        --probe->active;
    }
};
struct ProbedStrategy {
    std::shared_ptr<Lease> lease;
    StrategyDecision onBar(const StrategyContext&) { return std::nullopt; }
};

TEST_F(NativeBatchRunnerTest, WorkerLimitIsRespectedAndTwoWorkersActuallyOverlap) {
    auto probe = std::make_shared<Probe>();
    const auto factory = [probe] {
        auto lease = std::make_shared<Lease>(probe);
        std::unique_lock lock{probe->mutex};
        if (!probe->cv.wait_for(lock, 2s, [&] { return probe->entered >= 2; })) {
            throw std::runtime_error("second worker did not overlap");
        }
        return ProbedStrategy{std::move(lease)};
    };
    using Job = NativeBacktestJob<decltype(factory)>;
    std::vector<Job> jobs;
    for (int i = 0; i < 12; ++i) jobs.push_back({CandidateId{std::to_string(i)}, factory});
    const auto results = runner_.run(std::span<const Job>{jobs}, context_, {BatchBackend::NATIVE, 2});
    EXPECT_EQ(probe->peak, 2);
    EXPECT_EQ(probe->active, 0);
    EXPECT_EQ(probe->entered, 12);
    for (const auto& result : results) EXPECT_EQ(result.status(), BacktestStatus::SUCCESS);
}

TEST_F(NativeBatchRunnerTest, WorkersAreCappedByJobsAndCanUseAutomaticSelection) {
    const auto jobs = graphJobs(2);
    const auto capped = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_, {BatchBackend::NATIVE, 100});
    const auto automatic = runner_.run(std::span<const GraphBacktestJob>{jobs}, context_);
    ASSERT_EQ(capped.size(), 2u);
    ASSERT_EQ(automatic.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) expectMetrics(automatic[i], *capped[i].metrics());
}

TEST(NativeBatchWorkerTest, StartupFailureDrainsAlreadyStartedWorkerBeforeThrowing) {
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    std::promise<void> started;
    auto ready = started.get_future();
    auto worker = [&] {
        started.set_value();
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (!stop.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        finished.store(true);
    };
    int launches = 0;
    auto launcher = [&](auto action) -> std::future<void> {
        if (++launches == 2) {
            if (ready.wait_for(2s) != std::future_status::ready) throw std::runtime_error("worker never started");
            throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
        }
        return std::async(std::launch::async, action);
    };
    EXPECT_THROW(native_batch_detail::launchAndWait(3, worker, stop, launcher), std::system_error);
    EXPECT_EQ(launches, 2);
    EXPECT_TRUE(stop.load());
    EXPECT_TRUE(finished.load());
}

TEST(NativeBatchWorkerTest, WorkerFailureStopsAndDrainsOtherWorkerBeforeThrowing) {
    std::atomic<bool> stop{false};
    std::atomic<bool> finished{false};
    std::atomic<int> next{0};
    std::promise<void> started;
    auto ready = started.get_future();
    auto worker = [&] {
        if (next.fetch_add(1) == 0) {
            started.set_value();
            const auto deadline = std::chrono::steady_clock::now() + 2s;
            while (!stop.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
            finished.store(true);
        } else {
            if (ready.wait_for(2s) != std::future_status::ready) throw std::logic_error("worker never started");
            throw std::runtime_error("fatal worker error");
        }
    };
    EXPECT_THROW(native_batch_detail::launchAndWait(2, worker, stop, native_batch_detail::AsyncLauncher{}), std::runtime_error);
    EXPECT_TRUE(stop.load());
    EXPECT_TRUE(finished.load());
    EXPECT_EQ(next.load(), 2);
}

} // namespace
