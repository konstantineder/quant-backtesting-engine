#include "execution/trading_constraint_model.hpp"
#include "order/pending_order_book.hpp"
#include <gtest/gtest.h>
#include <limits>

namespace {
constexpr InstrumentIndex kSlot{0};
const Date kDate = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};

Fill candidate(double quantity, double price = 100.0, double fee = 0.0) {
    return Fill{OrderId{1}, kSlot, quantity, price, fee, kDate, 1};
}
Account account(double cash = 10'000.0, double multiplier = 1.0) {
    return Account{cash, {InstrumentTradingSpec{multiplier, SettlementConvention::PREMIUM}}};
}
const TradingConstraintModel cashOnly{TradingConstraintMode::CASH_ONLY};
}

TEST(TradingConstraintTest, UnrestrictedAllowsNegativeCashAndShortSelling) {
    const TradingConstraintModel model{TradingConstraintMode::UNRESTRICTED};
    const auto a = account();
    EXPECT_FALSE(model.check(a, candidate(100, 102)));
    EXPECT_FALSE(model.check(a, candidate(-1)));
}
TEST(TradingConstraintTest, CashOnlyRejectsInsufficientCash) {
    EXPECT_EQ(cashOnly.check(account(), candidate(100, 102)),
              OrderRejectionReason::INSUFFICIENT_CASH);
}
TEST(TradingConstraintTest, CashOnlyAcceptsExactCashBoundary) {
    EXPECT_FALSE(cashOnly.check(account(), candidate(100)));
    EXPECT_EQ(cashOnly.check(account(), candidate(100, std::nextafter(100.0, 101.0))),
              OrderRejectionReason::INSUFFICIENT_CASH);
}
TEST(TradingConstraintTest, CashOnlyIncludesCommissionAndMultiplier) {
    EXPECT_EQ(cashOnly.check(account(), candidate(100, 100, 2)),
              OrderRejectionReason::INSUFFICIENT_CASH);
    EXPECT_EQ(cashOnly.check(account(10'000, 100), candidate(2, 60)),
              OrderRejectionReason::INSUFFICIENT_CASH);
}
TEST(TradingConstraintTest, CashOnlyAllowsClosingAndRejectsShortOpeningOrReversal) {
    auto a = account();
    EXPECT_EQ(cashOnly.check(a, candidate(-1)),
              OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
    a.applyFill(candidate(10));
    EXPECT_FALSE(cashOnly.check(a, candidate(-10)));
    EXPECT_EQ(cashOnly.check(a, candidate(-11)),
              OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
    // Both rules violated: short prohibition has priority.
    EXPECT_EQ(cashOnly.check(a, candidate(-11, 100, 20'000)),
              OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
}
TEST(TradingConstraintTest, CashOnlyRejectsFeeDrivenCashDeficit) {
    auto a = account(100);
    a.applyFill(candidate(1));
    EXPECT_EQ(cashOnly.check(a, candidate(-1, 100, 101)),
              OrderRejectionReason::INSUFFICIENT_CASH);
}
TEST(TradingConstraintTest, ChecksDoNotMutateAccount) {
    auto a = account();
    a.applyFill(candidate(10, 100, 2));
    EXPECT_FALSE(cashOnly.check(a, candidate(1)));
    EXPECT_TRUE(cashOnly.check(a, candidate(100)));
    EXPECT_DOUBLE_EQ(a.cash(), 8998);
    EXPECT_DOUBLE_EQ(a.totalFees(), 2);
    EXPECT_DOUBLE_EQ(a.realizedPnL(), 0);
    EXPECT_DOUBLE_EQ(a.position(kSlot).quantity(), 10);
    EXPECT_DOUBLE_EQ(a.position(kSlot).averagePrice(), 100);
}
TEST(TradingConstraintTest, RejectsInvalidModeAndInstrument) {
    EXPECT_THROW(TradingConstraintModel{static_cast<TradingConstraintMode>(99)},
                 std::invalid_argument);
    const Fill wrong{OrderId{1}, InstrumentIndex{1}, 1, 100, 0, kDate, 1};
    EXPECT_THROW((void)cashOnly.check(account(), wrong), std::out_of_range);
}
TEST(TradingConstraintTest, ArithmeticFailuresPropagate) {
    const double huge = std::numeric_limits<double>::max();
    EXPECT_THROW((void)cashOnly.check(account(), candidate(huge, 2)), std::overflow_error);
    EXPECT_THROW((void)cashOnly.check(account(huge), candidate(-1, huge)),
                 std::overflow_error);
    auto a = account(0);
    a.applyFill(candidate(huge, std::numeric_limits<double>::min()));
    EXPECT_THROW((void)cashOnly.check(a, candidate(huge, std::numeric_limits<double>::min())),
                 std::overflow_error);
}

TEST(OrderRejectionTest, RejectsActiveAndPartiallyFilledOrdersAndClearsPendingOnce) {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"EQ", "EQ"});
    const auto universe = InstrumentUniverse::fromInstrumentIds(std::vector<std::string>{"EQ"}, registry);
    for (double quantity : {10.0, -10.0}) {
        for (bool partial : {false, true}) {
            PendingOrderBook book{universe};
            book.submit(MarketOrder{OrderId{1}, kSlot, quantity}, 0);
            book.submit(MarketOrder{OrderId{2}, kSlot, quantity}, 0);
            if (partial) book.applyFill(candidate(quantity / 2));
            const double remainder = partial ? quantity / 2 : quantity;
            book.reject(OrderId{1});
            EXPECT_EQ(book.get(OrderId{1}).status(), OrderStatus::REJECTED);
            EXPECT_TRUE(book.get(OrderId{1}).isTerminal());
            EXPECT_DOUBLE_EQ(book.get(OrderId{1}).remainingQuantity(), remainder);
            EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), quantity);
            EXPECT_THROW(book.reject(OrderId{1}), std::runtime_error);
            EXPECT_THROW(book.cancel(OrderId{1}), std::runtime_error);
            EXPECT_THROW(book.applyFill(candidate(quantity / 2)), std::runtime_error);
            EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), quantity);
            book.removeTerminal();
            ASSERT_EQ(book.size(), 1u);
            EXPECT_EQ(book.orders()[0].orderId(), OrderId{2});
            EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), quantity);
            book.reject(OrderId{2});
            book.removeTerminal();
            EXPECT_TRUE(book.empty());
            EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), 0);
            // No stale pending exposure prevents an opposing replacement.
            book.submit(MarketOrder{OrderId{3}, kSlot, -quantity}, 2);
            EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), -quantity);
        }
    }
}
TEST(OrderRejectionTest, FilledAndCancelledOrdersCannotBeRejected) {
    OrderState filled{MarketOrder{OrderId{1}, kSlot, 1}, 0};
    filled.applyFill(candidate(1));
    EXPECT_THROW(filled.reject(), std::runtime_error);
    EXPECT_EQ(filled.status(), OrderStatus::FILLED);
    OrderState cancelled{MarketOrder{OrderId{1}, kSlot, 1}, 0};
    cancelled.cancel();
    EXPECT_THROW(cancelled.reject(), std::runtime_error);
    EXPECT_EQ(cancelled.status(), OrderStatus::CANCELLED);
}
