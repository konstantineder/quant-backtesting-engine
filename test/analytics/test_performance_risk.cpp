#include "analytics/performance_risk.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

AccountValuation valuation(double long_value, double short_value, double equity) {
    AccountValuation result;
    result.long_market_value = long_value;
    result.short_market_value = short_value;
    result.position_market_value = long_value - short_value;
    result.equity = equity;
    result.cash = equity - result.position_market_value;
    return result;
}

PortfolioRisk riskForValuation(const AccountValuation& value) {
    const std::array market_values{value.long_market_value, -value.short_market_value};
    return computePortfolioRisk(value, market_values);
}

void expectRisk(const PortfolioRisk& actual, double long_value,
                double short_value, double gross, double net,
                double leverage, double net_ratio) {
    EXPECT_DOUBLE_EQ(actual.long_exposure, long_value);
    EXPECT_DOUBLE_EQ(actual.short_exposure, short_value);
    EXPECT_DOUBLE_EQ(actual.gross_exposure, gross);
    EXPECT_DOUBLE_EQ(actual.net_exposure, net);
    ASSERT_TRUE(actual.gross_leverage.has_value());
    ASSERT_TRUE(actual.net_exposure_ratio.has_value());
    EXPECT_NEAR(*actual.gross_leverage, leverage, 1e-12);
    EXPECT_NEAR(*actual.net_exposure_ratio, net_ratio, 1e-12);
}

} // namespace

TEST(PortfolioRiskTest, CashOnlyHasZeroExposure) {
    expectRisk(riskForValuation(valuation(0, 0, 10'000)), 0, 0, 0, 0, 0, 0);
}

TEST(PortfolioRiskTest, LongOnlyExposure) {
    expectRisk(riskForValuation(valuation(8'000, 0, 10'000)),
               8'000, 0, 8'000, 8'000, 0.8, 0.8);
}

TEST(PortfolioRiskTest, ShortOnlyExposure) {
    expectRisk(riskForValuation(valuation(0, 5'000, 10'000)),
               0, 5'000, 5'000, -5'000, 0.5, -0.5);
}

TEST(PortfolioRiskTest, MixedLongShortExposure) {
    expectRisk(riskForValuation(valuation(15'000, 5'000, 10'000)),
               15'000, 5'000, 20'000, 10'000, 2, 1);
}

TEST(PortfolioRiskTest, MarketNeutralStillHasGrossExposure) {
    expectRisk(riskForValuation(valuation(5'000, 5'000, 10'000)),
               5'000, 5'000, 10'000, 0, 1, 0);
}

TEST(PortfolioRiskTest, NonPositiveEquityLeavesRatiosEmpty) {
    for (double equity : {0.0, -100.0}) {
        SCOPED_TRACE(equity);
        const auto risk = riskForValuation(valuation(15'000, 5'000, equity));
        EXPECT_DOUBLE_EQ(risk.long_exposure, 15'000);
        EXPECT_DOUBLE_EQ(risk.short_exposure, 5'000);
        EXPECT_DOUBLE_EQ(risk.gross_exposure, 20'000);
        EXPECT_DOUBLE_EQ(risk.net_exposure, 10'000);
        EXPECT_FALSE(risk.gross_leverage.has_value());
        EXPECT_FALSE(risk.net_exposure_ratio.has_value());
    }
}

TEST(PortfolioRiskTest, RejectsInvalidInputs) {
    EXPECT_THROW((void)riskForValuation(valuation(-1, 0, 10'000)),
                 std::invalid_argument);
    EXPECT_THROW((void)riskForValuation(valuation(0, -1, 10'000)),
                 std::invalid_argument);
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)riskForValuation(valuation(invalid, 0, 10'000)),
                     std::invalid_argument);
        EXPECT_THROW((void)riskForValuation(valuation(0, invalid, 10'000)),
                     std::invalid_argument);
        EXPECT_THROW((void)riskForValuation(valuation(0, 0, invalid)),
                     std::invalid_argument);
    }
}

TEST(PortfolioRiskTest, RejectsExposureOverflow) {
    const double huge = std::numeric_limits<double>::max();
    // Test both branches: invalid exposure must throw even without ratios.
    for (double equity : {10'000.0, 0.0, -100.0}) {
        EXPECT_THROW((void)riskForValuation(valuation(huge, huge, equity)),
                     std::overflow_error);
    }
}

TEST(PortfolioRiskTest, RejectsRatioOverflow) {
    // Finite exposures and strictly positive equity, but the ratio exceeds max().
    const double tiny_equity = std::numeric_limits<double>::min() / 100.0;
    ASSERT_GT(tiny_equity, 0.0);
    EXPECT_THROW((void)riskForValuation(valuation(1, 0, tiny_equity)),
                 std::overflow_error);
    EXPECT_THROW((void)riskForValuation(valuation(0, 1, tiny_equity)),
                 std::overflow_error);
}

TEST(PortfolioRiskTest, DoesNotMutateValuation) {
    const auto input = valuation(15'000, 5'000, 10'000);
    const auto first = riskForValuation(input);
    const auto second = riskForValuation(input);
    EXPECT_DOUBLE_EQ(input.long_market_value, 15'000);
    EXPECT_DOUBLE_EQ(input.short_market_value, 5'000);
    EXPECT_DOUBLE_EQ(input.position_market_value, 10'000);
    EXPECT_DOUBLE_EQ(input.equity, 10'000);
    EXPECT_DOUBLE_EQ(input.cash, 0);
    EXPECT_DOUBLE_EQ(first.gross_exposure, second.gross_exposure);
    EXPECT_EQ(first.gross_leverage, second.gross_leverage);
}

TEST(PortfolioRiskTest, IncludesConcentrationOfIndividualPositionsInSameSnapshot) {
    const std::array values{750.0, 125.0, -125.0, 0.0};
    const auto risk = computePortfolioRisk(valuation(875, 125, 1000), values);
    expectRisk(risk, 875, 125, 1000, 750, 1, .75);
    EXPECT_EQ(risk.nonzero_market_value_positions, 3u);
    ASSERT_TRUE(risk.largest_position_share.has_value());
    ASSERT_TRUE(risk.herfindahl_index.has_value());
    EXPECT_NEAR(*risk.largest_position_share, .75, 1e-12);
    EXPECT_NEAR(*risk.herfindahl_index, .59375, 1e-12);
}

TEST(PortfolioRiskTest, NonPositiveEquityDoesNotSuppressConcentration) {
    const std::array values{750.0, -250.0};
    for (double equity : {0.0, -100.0}) {
        const auto risk = computePortfolioRisk(valuation(750, 250, equity), values);
        EXPECT_FALSE(risk.gross_leverage.has_value());
        EXPECT_FALSE(risk.net_exposure_ratio.has_value());
        EXPECT_EQ(risk.nonzero_market_value_positions, 2u);
        ASSERT_TRUE(risk.largest_position_share.has_value());
        ASSERT_TRUE(risk.herfindahl_index.has_value());
        EXPECT_NEAR(*risk.largest_position_share, .75, 1e-12);
        EXPECT_NEAR(*risk.herfindahl_index, .625, 1e-12);
    }
}

TEST(PortfolioRiskTest, RejectsInvalidIndividualMarketValues) {
    const auto input = valuation(1000, 0, 1000);
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        const std::array values{invalid};
        EXPECT_THROW((void)computePortfolioRisk(input, values), std::invalid_argument);
    }
}

namespace {

PortfolioRisk concentration(std::span<const double> values) {
    PortfolioRisk snapshot;
    computePortfolioConcentration(values, snapshot);
    return snapshot;
}

void expectConcentration(const PortfolioRisk& snapshot,
                         std::size_t positions, double largest, double herfindahl) {
    EXPECT_EQ(snapshot.nonzero_market_value_positions, positions);
    ASSERT_TRUE(snapshot.largest_position_share.has_value());
    ASSERT_TRUE(snapshot.herfindahl_index.has_value());
    EXPECT_NEAR(*snapshot.largest_position_share, largest, 1e-12);
    EXPECT_NEAR(*snapshot.herfindahl_index, herfindahl, 1e-12);
}

} // namespace

TEST(PortfolioConcentrationTest, EmptyPortfolioAndZeroValues) {
    for (const auto& values : {std::vector<double>{}, std::vector<double>{0.0, -0.0, 0.0}}) {
        const auto snapshot = concentration(values);
        EXPECT_EQ(snapshot.nonzero_market_value_positions, 0u);
        EXPECT_FALSE(snapshot.largest_position_share.has_value());
        EXPECT_FALSE(snapshot.herfindahl_index.has_value());
    }
}

TEST(PortfolioConcentrationTest, SinglePositionIsFullyConcentrated) {
    // Include a short-only position to catch a signed largest-share regression.
    for (double value : {1000.0, -1000.0}) {
        const std::array values{value};
        expectConcentration(concentration(values), 1, 1.0, 1.0);
    }
}

TEST(PortfolioConcentrationTest, EqualPositionsShareExposureEqually) {
    const std::array values{1000.0, 1000.0};
    expectConcentration(concentration(values), 2, 0.5, 0.5);
}

TEST(PortfolioConcentrationTest, UnequalPositionsHaveExpectedHerfindahlIndex) {
    const std::array values{750.0, 250.0};
    expectConcentration(concentration(values), 2, 0.75, 0.625);
}

TEST(PortfolioConcentrationTest, MarketNeutralPortfolioStillHasConcentration) {
    const std::array values{1000.0, -1000.0};
    expectConcentration(concentration(values), 2, 0.5, 0.5);
}

TEST(PortfolioConcentrationTest, ZeroValuesWithExistingPositions) {
    const std::array values{100.0, 0.0, -50.0, 0.0};
    expectConcentration(concentration(values), 2, 2.0 / 3.0, 5.0 / 9.0);
}

TEST(PortfolioConcentrationTest, OrderAndSignIndependence) {
    // Reorder positions, flip all signs, and change individual signs.
    for (const auto& values : {std::vector<double>{100, -50, 25},
                              std::vector<double>{-50, 25, 100},
                              std::vector<double>{-100, 50, -25},
                              std::vector<double>{-100, -50, 25}}) {
        expectConcentration(concentration(values), 3, 4.0 / 7.0, 3.0 / 7.0);
    }
}

TEST(PortfolioConcentrationTest, ScalingInvariance) {
    for (double scale : {0.5, 1.0, 2.0, -2.0}) {
        const std::array values{100 * scale, -50 * scale, 25 * scale};
        expectConcentration(concentration(values), 3, 4.0 / 7.0, 3.0 / 7.0);
    }
}

TEST(PortfolioConcentrationTest, LargeAndSmallValues) {
    for (double value : {1e200, 1e-200}) {
        const std::array values{value, value};
        // Independent expected values: equally wrong results must not pass.
        expectConcentration(concentration(values), 2, 0.5, 0.5);
    }
}

TEST(PortfolioConcentrationTest, NonFiniteValues) {
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        const std::array first{invalid, 100.0};
        const std::array last{100.0, invalid};
        EXPECT_THROW((void)concentration(first), std::invalid_argument);
        EXPECT_THROW((void)concentration(last), std::invalid_argument);
    }
}

TEST(PortfolioConcentrationTest, GrossSumOverflowThrows) {
    const double huge = std::numeric_limits<double>::max();
    for (double sign : {1.0, -1.0}) {
        const std::array values{huge, sign * huge};
        EXPECT_THROW((void)concentration(values), std::overflow_error);
    }
}

TEST(PortfolioConcentrationTest, UpdatesOnlyConcentrationAndClearsItForFlatPortfolio) {
    PortfolioRisk snapshot;
    snapshot.long_exposure = 750;
    snapshot.short_exposure = 250;
    snapshot.gross_exposure = 1000;
    snapshot.net_exposure = 500;
    snapshot.gross_leverage = 1;
    snapshot.net_exposure_ratio = .5;
    const std::array values{750.0, -250.0};
    computePortfolioConcentration(values, snapshot);
    expectConcentration(snapshot, 2, .75, .625);
    EXPECT_DOUBLE_EQ(snapshot.long_exposure, 750);
    EXPECT_DOUBLE_EQ(snapshot.short_exposure, 250);
    EXPECT_DOUBLE_EQ(snapshot.gross_exposure, 1000);
    EXPECT_DOUBLE_EQ(snapshot.net_exposure, 500);
    ASSERT_TRUE(snapshot.gross_leverage.has_value());
    ASSERT_TRUE(snapshot.net_exposure_ratio.has_value());
    EXPECT_DOUBLE_EQ(*snapshot.gross_leverage, 1);
    EXPECT_DOUBLE_EQ(*snapshot.net_exposure_ratio, .5);
    computePortfolioConcentration({}, snapshot);
    EXPECT_EQ(snapshot.nonzero_market_value_positions, 0u);
    EXPECT_FALSE(snapshot.largest_position_share.has_value());
    EXPECT_FALSE(snapshot.herfindahl_index.has_value());
    EXPECT_DOUBLE_EQ(snapshot.gross_exposure, 1000);
}

TEST(PortfolioConcentrationTest, InvalidCalculationDoesNotPartiallyUpdateSnapshot) {
    PortfolioRisk snapshot;
    const std::array valid{750.0, -250.0};
    computePortfolioConcentration(valid, snapshot);
    const std::array invalid{100.0, std::numeric_limits<double>::quiet_NaN()};
    EXPECT_THROW(computePortfolioConcentration(invalid, snapshot), std::invalid_argument);
    expectConcentration(snapshot, 2, .75, .625);
    const double huge = std::numeric_limits<double>::max();
    const std::array overflow{huge, huge};
    EXPECT_THROW(computePortfolioConcentration(overflow, snapshot), std::overflow_error);
    expectConcentration(snapshot, 2, .75, .625);
}
