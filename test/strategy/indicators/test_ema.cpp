#include "strategy/indicators/ema.hpp"
#include <gtest/gtest.h>
#include <array>
#include <limits>

using indicators::EMA;

TEST(EMATest, SeedsWithSmaAndWeightsTheCurrentSampleByAlpha) {
    EMA indicator(3, .25);
    EXPECT_FALSE(indicator.ready());
    EXPECT_FALSE(indicator.update(10));
    EXPECT_FALSE(indicator.update(20));
    EXPECT_EQ(indicator.update(30), Observation{20});
    ASSERT_TRUE(indicator.ready());
    EXPECT_EQ(indicator.value(), Observation{20});
    EXPECT_EQ(indicator.update(40), Observation{25});
    EXPECT_EQ(indicator.update(50), Observation{31.25});
    EXPECT_EQ(indicator.value(), Observation{31.25});
}

TEST(EMATest, StaticBatchAndStreamingMatchHandCalculatedReference) {
    const std::array<Observation, 5> values{10, 20, 30, 40, 50};
    const std::vector<Observation> expected{std::nullopt, std::nullopt, 20, 25, 31.25};
    EXPECT_EQ(EMA::batch(values, .25, 3), expected);
    EMA indicator(3, .25);
    for (std::size_t i = 0; i < values.size(); ++i) {
        EXPECT_EQ(indicator.update(values[i]), expected[i]);
        EXPECT_EQ(EMA::calculate(std::span(values).first(i + 1), .25, 3), expected[i]);
    }
    const std::array<double, 5> prices{10, 20, 30, 40, 50};
    EXPECT_EQ(EMA::calculate(prices, .25, 3), Observation{31.25});
    EXPECT_FALSE(EMA::calculate(std::span<const Observation>{}, .25, 3));
    EXPECT_FALSE(EMA::calculate(std::span<const double>{}, .25, 3));
}

TEST(EMATest, MissingInputsAreSkippedAndRetainTheLastReadyValue) {
    const std::array<Observation, 6> values{10, std::nullopt, 20, 30, std::nullopt, 40};
    const std::vector<Observation> expected{std::nullopt, std::nullopt, std::nullopt, 20, 20, 25};
    EXPECT_EQ(EMA::batch(values, .25, 3), expected);
    EXPECT_EQ(EMA::calculate(values, .25, 3), Observation{25});
}

TEST(EMATest, AlphaOneUsesCurrentInputAfterSeedAndPeriodOneIsImmediatelyReady) {
    EMA indicator(2, 1);
    EXPECT_FALSE(indicator.update(10));
    EXPECT_EQ(indicator.update(20), Observation{15});
    EXPECT_EQ(indicator.update(40), Observation{40});
    EMA single(1, .25);
    EXPECT_EQ(single.update(10), Observation{10});
    EXPECT_EQ(single.update(14), Observation{11});
}

TEST(EMATest, InvalidInputDoesNotChangeWarmupOrReadyStateAndResetPreservesConfiguration) {
    EMA indicator(2, .25);
    EXPECT_FALSE(indicator.update(10));
    EXPECT_THROW((void)indicator.update(std::numeric_limits<double>::quiet_NaN()), std::domain_error);
    EXPECT_EQ(indicator.update(30), Observation{20});
    EXPECT_THROW((void)indicator.update(std::numeric_limits<double>::infinity()), std::domain_error);
    EXPECT_EQ(indicator.value(), Observation{20});
    EXPECT_EQ(indicator.update(40), Observation{25});
    indicator.reset();
    EXPECT_EQ(indicator.period(), 2u);
    EXPECT_FALSE(indicator.ready());
    EXPECT_FALSE(indicator.value());
    EXPECT_FALSE(indicator.update(100));
    EXPECT_EQ(indicator.update(200), Observation{150});
    EXPECT_EQ(indicator.update(300), Observation{187.5});
}

TEST(EMATest, InvalidConfigurationIsRejectedByEveryEntryPoint) {
    EXPECT_THROW((void)EMA(0, .5), std::invalid_argument);
    const std::array<Observation, 1> values{10};
    for (double alpha : {0., -.1, 1.1, std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)EMA(2, alpha), std::invalid_argument);
        EXPECT_THROW((void)EMA::calculate(values, alpha, 2), std::invalid_argument);
        EXPECT_THROW((void)EMA::batch(values, alpha, 2), std::invalid_argument);
    }
    EXPECT_THROW((void)EMA::calculate(values, .5, 0), std::invalid_argument);
    EXPECT_THROW((void)EMA::batch(values, .5, 0), std::invalid_argument);
}

TEST(EMATest, FiniteOppositeSignEndpointsDoNotOverflowTheRecurrence) {
    EMA indicator(1, .5);
    const auto max = std::numeric_limits<double>::max();
    EXPECT_EQ(indicator.update(max), Observation{max});
    EXPECT_EQ(indicator.update(-max), Observation{0});
}
