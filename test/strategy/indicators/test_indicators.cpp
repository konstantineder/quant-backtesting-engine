#include "strategy/indicators/lag.hpp"
#include "strategy/indicators/sma.hpp"
#include "strategy/indicators/rolling_std.hpp"
#include <gtest/gtest.h>
#include <array>
#include <cmath>
#include <limits>

TEST(IndicatorClassTest, StaticCalculationsAndEmptyInputs) {
    const std::array<Observation, 3> samples{1.0, 3.0, 5.0};
    EXPECT_EQ(indicators::SMA::calculate(samples), Observation{3.0});
    EXPECT_EQ(indicators::RollingStd::calculate(samples, 1), Observation{2.0});
    EXPECT_EQ(indicators::Lag::calculate(samples), Observation{3.0});
    EXPECT_FALSE(indicators::SMA::calculate(std::span<const Observation>{}));
    EXPECT_FALSE(indicators::RollingStd::calculate({}));
    EXPECT_FALSE(indicators::Lag::calculate({}));
    EXPECT_THROW((void)indicators::RollingStd::calculate(samples, 3), std::invalid_argument);
    EXPECT_THROW((void)indicators::Lag::calculate(samples, 0), std::invalid_argument);
    const std::array<double, 3> prices{1, 3, 5};
    EXPECT_EQ(indicators::SMA::calculate(prices), Observation{3.0});
}

TEST(IndicatorClassTest, BatchAndStreamingMatchIndependentWindowCalculations) {
    const std::array<Observation, 9> input{1, 3, std::nullopt, 5, 7, 9, 11, std::nullopt, 13};
    const auto means = indicators::SMA::batch(input, 3);
    const auto deviations = indicators::RollingStd::batch(input, 3, 1);
    const auto lags = indicators::Lag::batch(input, 2);
    indicators::SMA mean(3);
    indicators::RollingStd deviation(3, 1);
    indicators::Lag lag(2);
    for (std::size_t i = 0; i < input.size(); ++i) {
        EXPECT_EQ(mean.update(input[i]), means[i]);
        EXPECT_EQ(deviation.update(input[i]), deviations[i]);
        EXPECT_EQ(lag.update(input[i]), lags[i]);
        const auto prefix = std::span(input).first(i + 1);
        EXPECT_EQ(lags[i], indicators::Lag::calculate(prefix, 2));
        if (i < 2) { EXPECT_FALSE(means[i]); EXPECT_FALSE(deviations[i]); continue; }
        EXPECT_EQ(means[i], indicators::SMA::calculate(prefix.last(3)));
        const auto expected = indicators::RollingStd::calculate(prefix.last(3), 1);
        ASSERT_EQ(deviations[i].has_value(), expected.has_value());
        if (expected) EXPECT_NEAR(*deviations[i], *expected, 1e-12);
    }
}

TEST(IndicatorClassTest, ResetPreservesConfigurationAndClearsReadiness) {
    indicators::SMA mean(2);
    indicators::RollingStd deviation(2, 1);
    indicators::Lag lag(2);
    for (double value : {1., 3., 5.}) {
        (void)mean.update(value); (void)deviation.update(value); (void)lag.update(value);
    }
    ASSERT_TRUE(mean.ready()); ASSERT_TRUE(deviation.ready()); ASSERT_TRUE(lag.ready());
    mean.reset(); deviation.reset(); lag.reset();
    EXPECT_EQ(mean.window(), 2u); EXPECT_EQ(deviation.window(), 2u);
    EXPECT_EQ(deviation.ddof(), 1u); EXPECT_EQ(lag.periods(), 2u);
    EXPECT_FALSE(mean.value()); EXPECT_FALSE(deviation.value()); EXPECT_FALSE(lag.value());
    EXPECT_FALSE(mean.ready()); EXPECT_FALSE(deviation.ready()); EXPECT_FALSE(lag.ready());
    EXPECT_FALSE(mean.update(10)); EXPECT_EQ(mean.update(20), Observation{15});
    EXPECT_FALSE(deviation.update(10));
    EXPECT_NEAR(*deviation.update(20), std::sqrt(50.), 1e-12);
}

TEST(IndicatorClassTest, StaticAndBatchRejectNonFiniteInputs) {
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        const std::array<Observation, 2> samples{1, invalid};
        EXPECT_THROW((void)indicators::SMA::calculate(samples), std::domain_error);
        EXPECT_THROW((void)indicators::RollingStd::calculate(samples), std::domain_error);
        EXPECT_THROW((void)indicators::Lag::calculate(samples), std::domain_error);
        EXPECT_THROW((void)indicators::SMA::batch(samples, 2), std::domain_error);
        EXPECT_THROW((void)indicators::RollingStd::batch(samples, 2), std::domain_error);
        EXPECT_THROW((void)indicators::Lag::batch(samples), std::domain_error);
    }
}
