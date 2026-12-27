#include "backtesting/batch/batch_validation.hpp"
#include "backtesting/batch/backtest_job.hpp"
#include "strategy/sma_crossover_strategy.hpp"

#include <gtest/gtest.h>
#include <array>
#include <span>
#include <string>
#include <vector>

namespace {
struct NoId {};
struct WrongId { int id; };
struct SimpleFactory {
    StatefulSmaCrossoverStrategy operator()() const { return {0, 1, 2}; }
};
static_assert(CandidateJob<GraphBacktestJob>);
static_assert(CandidateJob<NativeBacktestJob<SimpleFactory>>);
static_assert(!CandidateJob<NoId>);
static_assert(!CandidateJob<WrongId>);
}

TEST(BatchValidationTest, EmptyGraphAndNativeListsAreValid) {
    EXPECT_NO_THROW(validateCandidateIds(std::span<const GraphBacktestJob>{}));
    EXPECT_NO_THROW(validateCandidateIds(std::span<const NativeBacktestJob<SimpleFactory>>{}));
}

TEST(BatchValidationTest, UniqueIdsPreserveJobOrderAndDoNotInitializeGraphs) {
    const std::array<GraphBacktestJob, 2> jobs{{{CandidateId{"second"}, nullptr}, {CandidateId{"first"}, nullptr}}};
    // Null plans would fail initialization: preflight must only inspect IDs.
    EXPECT_NO_THROW(validateCandidateIds(std::span<const GraphBacktestJob>{jobs}));
    EXPECT_EQ(jobs[0].id.value(), "second");
    EXPECT_EQ(jobs[1].id.value(), "first");
}

TEST(BatchValidationTest, ReportsNonAdjacentDuplicateIdInMessage) {
    const std::vector<GraphBacktestJob> jobs{{CandidateId{"duplicate"}}, {CandidateId{"other"}}, {CandidateId{"duplicate"}}};
    try {
        validateCandidateIds(std::span<const GraphBacktestJob>{jobs});
        FAIL() << "Expected duplicate candidate rejection";
    } catch (const std::invalid_argument& error) {
        EXPECT_NE(std::string{error.what()}.find("duplicate"), std::string::npos);
    }
}

TEST(BatchValidationTest, NativeValidationNeverCallsFactoryForValidOrDuplicateJobs) {
    int calls = 0;
    const auto factory = [&calls]() -> StatefulSmaCrossoverStrategy {
        ++calls;
        throw std::runtime_error("must not initialize during preflight");
    };
    using Job = NativeBacktestJob<decltype(factory)>;
    std::vector<Job> jobs{{CandidateId{"one"}, factory}, {CandidateId{"two"}, factory}};
    EXPECT_NO_THROW(validateCandidateIds(std::span<const Job>{jobs}));
    jobs[1].id = CandidateId{"one"};
    EXPECT_THROW(validateCandidateIds(std::span<const Job>{jobs}), std::invalid_argument);
    EXPECT_EQ(calls, 0);
}
