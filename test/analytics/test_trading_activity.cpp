#include "analytics/trading_activity.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

const std::array<InstrumentTradingSpec, 1> kSpecs{
    InstrumentTradingSpec{1.0, SettlementConvention::PREMIUM}
};

Fill fill(double quantity, double price = 100.0, double fee = 0.0,
          InstrumentIndex instrument = InstrumentIndex{0}) {
    return Fill{OrderId{1}, instrument, quantity, price, fee,
                std::chrono::sys_days{std::chrono::year{2024}/1/1}, 1};
}

void expectActivity(const TradingActivitySnapshot& result, double buy, double sell,
                    double gross, double turnover) {
    EXPECT_DOUBLE_EQ(result.buy_notional, buy);
    EXPECT_DOUBLE_EQ(result.sell_notional, sell);
    EXPECT_DOUBLE_EQ(result.gross_traded_notional, gross);
    ASSERT_TRUE(result.turnover.has_value());
    EXPECT_NEAR(*result.turnover, turnover, 1e-12);
}

} // namespace

TEST(TradingActivityTest, NoFillsProduceZeroTurnover) {
    expectActivity(computeTradingActivity({}, kSpecs, 10'000), 0, 0, 0, 0);
    // An empty interval needs no instrument specifications.
    expectActivity(computeTradingActivity({}, {}, 10'000), 0, 0, 0, 0);
}

TEST(TradingActivityTest, BuyNotional) {
    const std::array fills{fill(10)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 1000, 0, 1000, .1);
}

TEST(TradingActivityTest, SellNotional) {
    const std::array fills{fill(-10)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 0, 1000, 1000, .1);
}

TEST(TradingActivityTest, RoundTripCountsBothSides) {
    const std::array fills{fill(10), fill(-10)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 1000, 1000, 2000, .2);
}

TEST(TradingActivityTest, RespectsContractMultiplier) {
    const std::array specs{InstrumentTradingSpec{100, SettlementConvention::PREMIUM}};
    for (double quantity : {2.0, -2.0}) {
        const std::array fills{fill(quantity, 3)};
        expectActivity(computeTradingActivity(fills, specs, 10'000),
                       quantity > 0 ? 600 : 0, quantity < 0 ? 600 : 0, 600, .06);
    }
}

TEST(TradingActivityTest, AccumulatesPartialFills) {
    const std::array fills{fill(2), fill(3), fill(5)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 1000, 0, 1000, .1);
    // Fractional quantities are supported without lot-size rounding.
    const std::array fractional{fill(.25), fill(.75)};
    expectActivity(computeTradingActivity(fractional, kSpecs, 10'000), 100, 0, 100, .01);
}

TEST(TradingActivityTest, CommissionDoesNotIncreaseNotional) {
    const std::array fills{fill(10, 100, 5)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 1000, 0, 1000, .1);
}

TEST(TradingActivityTest, UsesActualExecutionPriceIncludingSlippage) {
    const std::array fills{fill(10, 100.1, 5)};
    expectActivity(computeTradingActivity(fills, kSpecs, 10'000), 1001, 0, 1001, .1001);
}

TEST(TradingActivityTest, MultipleInstrumentsUseTheirOwnSpecs) {
    const std::array specs{
        InstrumentTradingSpec{1, SettlementConvention::PREMIUM},
        InstrumentTradingSpec{100, SettlementConvention::PREMIUM}
    };
    const std::array fills{
        fill(10), fill(-2, 3, 0, InstrumentIndex{1}), fill(-5)
    };
    expectActivity(computeTradingActivity(fills, specs, 10'000), 1000, 1100, 2100, .21);
}

TEST(TradingActivityTest, NonPositiveEquityLeavesTurnoverEmpty) {
    const std::array fills{fill(10), fill(-5)};
    for (double equity : {0.0, -100.0}) {
        const auto result = computeTradingActivity(fills, kSpecs, equity);
        EXPECT_DOUBLE_EQ(result.buy_notional, 1000);
        EXPECT_DOUBLE_EQ(result.sell_notional, 500);
        EXPECT_DOUBLE_EQ(result.gross_traded_notional, 1500);
        EXPECT_FALSE(result.turnover.has_value());
        EXPECT_FALSE(computeTradingActivity({}, kSpecs, equity).turnover.has_value());
    }
}

TEST(TradingActivityTest, RejectsNonFiniteEquity) {
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)computeTradingActivity({}, kSpecs, invalid), std::invalid_argument);
    }
}

TEST(TradingActivityTest, RejectsUnknownInstrument) {
    const std::array fills{fill(10, 100, 0, InstrumentIndex{1})};
    EXPECT_THROW((void)computeTradingActivity(fills, kSpecs, 10'000), std::out_of_range);
    EXPECT_THROW((void)computeTradingActivity(fills, {}, 10'000), std::out_of_range);
}

TEST(TradingActivityTest, RejectsNotionalOverflow) {
    const std::array fills{fill(std::numeric_limits<double>::max(), 2)};
    // Absolute volumes must remain representable even when turnover is omitted.
    for (double equity : {10'000.0, 0.0, -100.0}) {
        EXPECT_THROW((void)computeTradingActivity(fills, kSpecs, equity), std::overflow_error);
    }
    const std::array specs{InstrumentTradingSpec{2, SettlementConvention::PREMIUM}};
    const std::array scaled{fill(1, std::numeric_limits<double>::max())};
    EXPECT_THROW((void)computeTradingActivity(scaled, specs, 10'000), std::overflow_error);
}

TEST(TradingActivityTest, RejectsSideAggregateOverflow) {
    const double huge = std::numeric_limits<double>::max();
    for (double direction : {1.0, -1.0}) {
        const std::array fills{fill(direction, huge), fill(direction, huge)};
        EXPECT_THROW((void)computeTradingActivity(fills, kSpecs, 10'000), std::overflow_error);
    }
}

TEST(TradingActivityTest, RejectsGrossAggregateOverflow) {
    const double huge = std::numeric_limits<double>::max();
    const std::array fills{fill(1, huge), fill(-1, huge)};
    EXPECT_THROW((void)computeTradingActivity(fills, kSpecs, 10'000), std::overflow_error);
}

TEST(TradingActivityTest, RejectsTurnoverOverflow) {
    const std::array fills{fill(1, 1)};
    const double tiny = std::numeric_limits<double>::min() / 100;
    ASSERT_GT(tiny, 0);
    EXPECT_THROW((void)computeTradingActivity(fills, kSpecs, tiny), std::overflow_error);
}

TEST(TradingActivityTest, DoesNotMutateInputsOrAccumulateAcrossCalls) {
    const std::vector fills{fill(10, 100, 5), fill(-5)};
    const auto first = computeTradingActivity(fills, kSpecs, 10'000);
    const auto second = computeTradingActivity(fills, kSpecs, 10'000);
    expectActivity(first, 1000, 500, 1500, .15);
    expectActivity(second, 1000, 500, 1500, .15);
    EXPECT_DOUBLE_EQ(fills[0].quantity(), 10);
    EXPECT_DOUBLE_EQ(fills[0].price(), 100);
    EXPECT_DOUBLE_EQ(fills[0].fee(), 5);
    EXPECT_DOUBLE_EQ(fills[1].quantity(), -5);
    EXPECT_DOUBLE_EQ(kSpecs[0].contractMultiplier(), 1);
}
