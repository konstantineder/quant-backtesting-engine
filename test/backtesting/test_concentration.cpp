#include "analytics/portfolio_concentration.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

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
