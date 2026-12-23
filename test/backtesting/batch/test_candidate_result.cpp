#include "backtesting/batch/candidate_result.hpp"

#include <gtest/gtest.h>
#include <array>
#include <cstdint>
#include <type_traits>
#include <utility>

static_assert(!std::is_default_constructible_v<CandidateResult>);
static_assert(!std::is_default_constructible_v<CandidateId>);
static_assert(std::is_same_v<decltype(std::declval<CandidateResult&>().output()), const CandidateOutput&>);
static_assert(std::is_same_v<decltype(std::declval<CandidateResult&>().id()), const CandidateId&>);
static_assert(std::is_same_v<decltype(std::declval<CandidateResult&>().parameters()), std::span<const ParameterOverride>>);
static_assert(std::is_same_v<decltype(std::declval<CandidateResult&>().metrics()), const PerformanceMetrics*>);
static_assert(std::is_same_v<decltype(std::declval<CandidateResult&>().error()), const BacktestError*>);

TEST(CandidateResultTest, SuccessPreservesAllMetricsAndHasNoError) {
    const PerformanceMetrics metrics{.total_return = .25, .max_drawdown = .1,
        .volatility = .2, .sharpe_ratio = 1.5, .num_bars = 252, .annual_return = .26};
    const auto result = CandidateResult::success(CandidateId{"candidate-0042"}, {}, metrics);
    EXPECT_EQ(result.id(), CandidateId{"candidate-0042"});
    EXPECT_EQ(result.status(), BacktestStatus::SUCCESS);
    ASSERT_NE(result.metrics(), nullptr);
    EXPECT_EQ(result.error(), nullptr);
    EXPECT_TRUE(std::holds_alternative<PerformanceMetrics>(result.output()));
    EXPECT_DOUBLE_EQ(result.metrics()->total_return, metrics.total_return);
    EXPECT_DOUBLE_EQ(result.metrics()->max_drawdown, metrics.max_drawdown);
    EXPECT_DOUBLE_EQ(result.metrics()->volatility, metrics.volatility);
    EXPECT_DOUBLE_EQ(result.metrics()->sharpe_ratio, metrics.sharpe_ratio);
    EXPECT_EQ(result.metrics()->num_bars, metrics.num_bars);
    EXPECT_EQ(result.metrics()->annual_return, metrics.annual_return);
}

TEST(CandidateResultTest, FlatReturnsAndExplicitZeroMetricsRemainValidSuccesses) {
    const std::array<double, 3> equity{100., 100., 100.};
    const auto flat = CandidateResult::success(CandidateId{"flat"}, {}, computePerformanceMetrics(equity));
    ASSERT_NE(flat.metrics(), nullptr);
    EXPECT_EQ(flat.status(), BacktestStatus::SUCCESS);
    EXPECT_DOUBLE_EQ(flat.metrics()->total_return, 0.);
    EXPECT_EQ(flat.metrics()->num_bars, 3u);
    const auto empty = CandidateResult::success(CandidateId{"empty"}, {}, PerformanceMetrics{});
    EXPECT_EQ(empty.status(), BacktestStatus::SUCCESS);
    ASSERT_NE(empty.metrics(), nullptr);
    EXPECT_EQ(empty.metrics()->num_bars, 0u);
    EXPECT_EQ(empty.error(), nullptr);
}

TEST(CandidateResultTest, FailurePreservesPhaseAndMessageWithoutDefaultMetrics) {
    for (const auto phase : {BacktestErrorPhase::INITIALIZATION, BacktestErrorPhase::EXECUTION,
                             BacktestErrorPhase::METRICS}) {
        const auto result = CandidateResult::failure(CandidateId{"failed"}, {}, {phase, "division by zero"});
        EXPECT_EQ(result.status(), BacktestStatus::FAILED);
        EXPECT_EQ(result.metrics(), nullptr);
        ASSERT_NE(result.error(), nullptr);
        EXPECT_EQ(result.error()->phase, phase);
        EXPECT_EQ(result.error()->message, "division by zero");
        EXPECT_TRUE(std::holds_alternative<BacktestError>(result.output()));
    }
}

TEST(CandidateResultTest, OwnsMetadataAndErrorAfterSourcesChangeOrExpire) {
    const auto make_result = [] {
        CandidateId id{"owned"};
        std::vector<ParameterOverride> parameters{{"window", std::int64_t{20}}, {"entry", 2.}, {"enabled", true}};
        BacktestError error{BacktestErrorPhase::INITIALIZATION, "invalid window"};
        auto result = CandidateResult::failure(id, parameters, error);
        id = CandidateId{"changed"};
        parameters[0].name = "changed";
        parameters[0].value = std::int64_t{99};
        error.message = "changed";
        return result;
    };
    const auto result = make_result();
    EXPECT_EQ(result.id().value(), "owned");
    ASSERT_EQ(result.parameters().size(), 3u);
    EXPECT_EQ(result.parameters()[0].name, "window");
    EXPECT_EQ(std::get<std::int64_t>(result.parameters()[0].value), 20);
    EXPECT_DOUBLE_EQ(std::get<double>(result.parameters()[1].value), 2.);
    EXPECT_TRUE(std::get<bool>(result.parameters()[2].value));
    ASSERT_NE(result.error(), nullptr);
    EXPECT_EQ(result.error()->message, "invalid window");
}

TEST(CandidateResultTest, SuccessAlsoOwnsParameterAndMetricStorage) {
    std::vector<ParameterOverride> parameters{{"window", std::int64_t{20}}};
    PerformanceMetrics metrics{.total_return = .25};
    const auto result = CandidateResult::success(CandidateId{"success"}, parameters, metrics);
    parameters.clear();
    metrics.total_return = -1.;
    ASSERT_EQ(result.parameters().size(), 1u);
    ASSERT_NE(result.metrics(), nullptr);
    EXPECT_DOUBLE_EQ(result.metrics()->total_return, .25);
}

TEST(CandidateResultTest, CopiesOwnIndependentOutcomes) {
    auto original = CandidateResult::failure(CandidateId{"failure"}, {}, {BacktestErrorPhase::EXECUTION, "failed"});
    const auto copy = original;
    original = CandidateResult::success(CandidateId{"replacement"}, {}, PerformanceMetrics{});
    EXPECT_EQ(copy.id().value(), "failure");
    EXPECT_EQ(copy.status(), BacktestStatus::FAILED);
    EXPECT_EQ(copy.metrics(), nullptr);
    ASSERT_NE(copy.error(), nullptr);
    EXPECT_EQ(copy.error()->message, "failed");
}
