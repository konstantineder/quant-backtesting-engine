#include "backtesting/backtest_engine.hpp"
#include "execution/liquidity_policy.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "financing/financing_model.hpp"
#include "analytics/account_valuator.hpp"
#include <gtest/gtest.h>
#include <limits>
#include <map>

namespace {
const Date kStart = std::chrono::sys_days{std::chrono::year{2024}/1/5}; // Friday
constexpr InstrumentIndex kSlot{0};

InstrumentRegistry makeRegistry() {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"EQ", "EQ"});
    registry.registerInstrument(Equity{"OTHER", "OTHER"});
    registry.registerInstrument(EuropeanOption{"OPT", "EQ", 100, kStart,
        kStart + std::chrono::days{365}, OptionType::CALL, 100});
    return registry;
}
const InstrumentRegistry kRegistry = makeRegistry();
InstrumentUniverse universe(std::vector<std::string> ids = {"EQ"}) {
    return InstrumentUniverse::fromInstrumentIds(ids, kRegistry);
}
HistoricalMarketData data(std::vector<double> volumes = {20, 20, 20, 20, 20},
                          std::vector<int> days = {0, 1, 2, 3, 4},
                          std::vector<std::string> ids = {"EQ"}, double price = 100,
                          std::vector<double> price_path = {}) {
    const auto rows = static_cast<Eigen::Index>(days.size());
    const auto cols = static_cast<Eigen::Index>(ids.size());
    OHLCVData ohlcv;
    ohlcv.open = MarketMatrix::Constant(rows, cols, price);
    ohlcv.close = MarketMatrix::Constant(rows, cols, price);
    ohlcv.high = MarketMatrix::Constant(rows, cols, price);
    ohlcv.low = MarketMatrix::Constant(rows, cols, price);
    ohlcv.volume = MarketMatrix::Zero(rows, cols);
    std::vector<Date> dates;
    for (std::size_t bar = 0; bar < days.size(); ++bar) {
        dates.push_back(kStart + std::chrono::days{days[bar]});
        if (!price_path.empty()) {
            for (Eigen::Index col = 0; col < cols; ++col) {
                ohlcv.open(bar, col) = price_path.at(bar);
                ohlcv.close(bar, col) = price_path.at(bar);
                ohlcv.high(bar, col) = price_path.at(bar);
                ohlcv.low(bar, col) = price_path.at(bar);
            }
        }
        for (Eigen::Index col = 0; col < cols; ++col) ohlcv.volume(bar, col) = volumes.at(bar);
    }
    return HistoricalMarketData{std::move(dates), std::move(ids), std::move(ohlcv)};
}
class Script final : public Strategy {
public:
    using Decisions = std::map<std::size_t, std::vector<double>>;
    explicit Script(Decisions script = {}) : script_(std::move(script)) {}
    bool onBar(const StrategyContext& context, TargetWeights& out) override {
        const auto it = script_.find(context.currentIndex());
        if (it == script_.end()) return false;
        out = TargetWeights{it->second};
        return true;
    }
    std::unique_ptr<Strategy> clone() const override { return std::make_unique<Script>(*this); }
private:
    Decisions script_;
};
BacktestConfig config(double cash = 1000) {
    BacktestConfig result;
    result.initial_cash = cash;
    return result;
}
auto partial(double rate = 0.1) {
    return ExecutionModel{NoSlippage{}, NoCommission{}, PreviousBarVolumeParticipation{rate}};
}
Fill fill(double quantity, double price = 100) {
    return Fill{OrderId{1}, kSlot, quantity, price, 0, kStart, 0};
}
Account account(double cash = 1000) { return Account::forUniverse(cash, universe()); }

// Events occur before fills on each bar. Both logs are needed for replay.
void expectReplay(const BacktestResult& result, const InstrumentUniverse& instruments,
                  const HistoricalMarketData& market, double cash) {
    Account replay = Account::forUniverse(cash, instruments);
    double event_sum = 0;
    for (std::size_t bar = 0; bar < market.numDates(); ++bar) {
        for (const auto& event : result.accountEventLog().events()) {
            if (event.barIndex() != bar) continue;
            EXPECT_EQ(event.date(), market.date(bar));
            replay.applyEvent(event);
            event_sum += event.amount();
        }
        for (const auto& f : result.fills()) {
            if (f.barIndex() == bar) replay.applyFill(f);
        }
    }
    std::vector<double> prices;
    for (std::size_t slot = 0; slot < instruments.size(); ++slot)
        prices.push_back(market.close(market.numDates()-1, slot));
    const auto actual = AccountValuator{}.evaluateWithPrices(replay, prices);
    const auto& expected = result.finalValuation();
    EXPECT_NEAR(actual.cash, expected.cash, 1e-9);
    EXPECT_NEAR(actual.equity, expected.equity, 1e-9);
    EXPECT_NEAR(actual.net_pnl, expected.net_pnl, 1e-9);
    EXPECT_NEAR(actual.total_fees, expected.total_fees, 1e-9);
    EXPECT_NEAR(actual.account_event_pnl, event_sum, 1e-9);
    EXPECT_NEAR(expected.equity - cash, expected.realized_pnl + expected.unrealized_pnl
                - expected.total_fees + expected.account_event_pnl, 1e-9);
}
}

TEST(LiquidityTest, SharedBudgetAndSubmissionPriority) {
    const auto instruments = universe();
    PendingOrderBook book{instruments};
    book.submit(MarketOrder{OrderId{1}, kSlot, 1}, 0);
    book.submit(MarketOrder{OrderId{2}, kSlot, 5}, 0);
    const auto market = data();
    const auto model = partial(); // 20 * .1 = 2 shared units.
    const auto fills = model.execute(book, market, instruments, 1);
    ASSERT_EQ(fills.size(), 2u);
    EXPECT_EQ(fills[0].orderId(), OrderId{1});
    EXPECT_EQ(fills[1].orderId(), OrderId{2});
    EXPECT_DOUBLE_EQ(fills[0].quantity(), 1);
    EXPECT_DOUBLE_EQ(fills[1].quantity(), 1);
    EXPECT_DOUBLE_EQ(book.pendingQuantity(kSlot), 6); // pure
    const auto repeated = model.execute(book, market, instruments, 1);
    ASSERT_EQ(repeated.size(), fills.size());
    EXPECT_DOUBLE_EQ(repeated[1].quantity(), 1);
}
TEST(LiquidityTest, BudgetsAreIndependentPerInstrument) {
    const auto instruments = universe({"EQ", "OTHER"});
    PendingOrderBook book{instruments};
    book.submit(MarketOrder{OrderId{1}, kSlot, 5}, 0);
    book.submit(MarketOrder{OrderId{2}, InstrumentIndex{1}, -5}, 0);
    const auto fills = partial().execute(book, data({20,20,20,20,20}, {0,1,2,3,4},
        {"EQ", "OTHER"}), instruments, 1);
    ASSERT_EQ(fills.size(), 2u);
    EXPECT_DOUBLE_EQ(fills[0].quantity(), 2);
    EXPECT_DOUBLE_EQ(fills[1].quantity(), -2);
}
TEST(LiquidityTest, UsesPreviousVolumeNeverCurrentOrFutureVolume) {
    const auto instruments = universe();
    PendingOrderBook book{instruments};
    book.submit(MarketOrder{OrderId{1}, kSlot, 100}, 0);
    const auto a = partial().execute(book, data({20,0,0,0,0}), instruments, 1);
    const auto b = partial().execute(book, data({20,1e9,1e9,1e9,1e9}), instruments, 1);
    ASSERT_EQ(a.size(), 1u);
    ASSERT_EQ(b.size(), 1u);
    EXPECT_DOUBLE_EQ(a[0].quantity(), 2);
    EXPECT_DOUBLE_EQ(a[0].quantity(), b[0].quantity());
    EXPECT_TRUE(partial().execute(book, data({0,1e9,0,0,0}), instruments, 1).empty());
    EXPECT_TRUE(partial(0).execute(book, data(), instruments, 1).empty());
    EXPECT_TRUE(partial().execute(book, data(), instruments, 0).empty());
}
TEST(LiquidityTest, PartialOrderPersistsAcrossBarsAndLastBarDoesNotLiquidate) {
    Script strategy{{{0, {1}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data(), partial());
    ASSERT_EQ(result.fills().size(), 4u); // 2 each bar, 2 remain after final bar.
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_DOUBLE_EQ(result.fills()[i].quantity(), 2);
        EXPECT_EQ(result.fills()[i].barIndex(), i+1);
        EXPECT_EQ(result.fills()[i].orderId(), OrderId{1});
    }
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 200);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 800);
    expectReplay(result, universe(), data(), 1000);
}
TEST(LiquidityTest, ReconciliationCancelsPartialRemainderBeforeFlattening) {
    Script strategy{{{0, {1}}, {1, {0}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data(), partial());
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 2);
    EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), -2);
    EXPECT_EQ(result.fills()[1].orderId(), OrderId{2});
    EXPECT_EQ(result.fills()[1].barIndex(), 2u);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 0);
    expectReplay(result, universe(), data(), 1000);
}
TEST(LiquidityTest, ShortOrdersFinishWithoutOverfilling) {
    Script strategy{{{0, {-0.5}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data(), partial());
    ASSERT_EQ(result.fills().size(), 3u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), -2);
    EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), -2);
    EXPECT_DOUBLE_EQ(result.fills()[2].quantity(), -1);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, -500);
}
TEST(LiquidityTest, CostsAreRecomputedForActualPartialQuantity) {
    const auto model = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2},
                                     PreviousBarVolumeParticipation{0.1}};
    Script strategy{{{0, {1}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data(), model);
    ASSERT_EQ(result.fills().size(), 4u);
    for (const auto& f : result.fills()) {
        EXPECT_DOUBLE_EQ(f.quantity(), 2);
        EXPECT_NEAR(f.price(), 100.1, 1e-12);
        EXPECT_NEAR(f.fee(), 0.04004, 1e-12);
    }
    EXPECT_NEAR(result.finalValuation().total_fees, 0.16016, 1e-12);
    EXPECT_NEAR(result.finalValuation().equity, 999.03984, 1e-9);
    expectReplay(result, universe(), data(), 1000);
}
TEST(LiquidityTest, CashConstraintStillRejectsUnaffordablePartialCandidate) {
    auto cfg = config(100);
    cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    Script strategy{{{0, {10}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), data(), partial());
    EXPECT_TRUE(result.fills().empty());
    ASSERT_EQ(result.rejections().size(), 1u);
    EXPECT_EQ(result.rejections()[0].reason, OrderRejectionReason::INSUFFICIENT_CASH);
}
TEST(LiquidityTest, QuoteValidatesRemainingQuantityTimingAndTerminalState) {
    const auto model = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2}};
    OrderState state{MarketOrder{OrderId{1}, kSlot, 10}, 0};
    state.applyFill(fill(4));
    const auto q = model.quote(state, 2.5, data(), universe(), 1);
    EXPECT_NEAR(q.price(), 100.1, 1e-12);
    EXPECT_NEAR(q.fee(), .05005, 1e-12);
    EXPECT_DOUBLE_EQ(state.remainingQuantity(), 6);
    EXPECT_THROW((void)model.quote(state, 7, data(), universe(), 1), std::invalid_argument);
    EXPECT_THROW((void)model.quote(state, -1, data(), universe(), 1), std::invalid_argument);
    EXPECT_THROW((void)model.quote(state, 0, data(), universe(), 1), std::invalid_argument);
    EXPECT_THROW((void)model.quote(state, 1, data(), universe(), 0), std::invalid_argument);
    state.reject();
    EXPECT_THROW((void)model.quote(state, 1, data(), universe(), 1), std::invalid_argument);
}
TEST(LiquidityTest, InvalidRatesFailEarly) {
    for (double rate : {-1.0, 1.01, std::numeric_limits<double>::infinity(),
                        std::numeric_limits<double>::quiet_NaN()}) {
        EXPECT_THROW(PreviousBarVolumeParticipation{rate}, std::invalid_argument);
    }
}
namespace {
struct InvalidLiquidity {
    double availableQuantity(const HistoricalMarketData&, InstrumentIndex, std::size_t) const {
        return std::numeric_limits<double>::quiet_NaN();
    }
};
}
TEST(LiquidityTest, InvalidCustomBudgetThrows) {
    PendingOrderBook book{universe()};
    book.submit(MarketOrder{OrderId{1}, kSlot, 10}, 0);
    const auto model = ExecutionModel{NoSlippage{}, NoCommission{}, InvalidLiquidity{}};
    EXPECT_THROW((void)model.execute(book, data(), universe(), 1), std::invalid_argument);
}

TEST(FinancingTest, CashInterestUsesCalendarDaysAndCompoundsAtBars) {
    auto cfg = config();
    cfg.financing.cash_interest_rate = .365; // .1% per day
    Script strategy;
    const auto market = data({20,20,20}, {0,3,4}); // Friday -> Monday -> Tuesday
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market);
    ASSERT_EQ(result.accountEventLog().events().size(), 2u);
    EXPECT_NEAR(result.accountEventLog().events()[0].amount(), 3, 1e-12);
    EXPECT_EQ(result.accountEventLog().events()[0].type(), AccountEventType::CASH_INTEREST);
    EXPECT_NEAR(result.accountEventLog().events()[1].amount(), 1.003, 1e-12);
    EXPECT_NEAR(result.finalValuation().cash, 1004.003, 1e-9);
    EXPECT_NEAR(result.finalValuation().account_event_pnl, 4.003, 1e-9);
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 0);
    EXPECT_NEAR(result.metrics().total_return, .004003, 1e-12);
    expectReplay(result, universe(), market, 1000);
}
TEST(FinancingTest, NoAccrualBeforeFirstBarOrAfterLastBar) {
    auto cfg = config();
    cfg.financing.cash_interest_rate = 1;
    Script strategy;
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), data({20},{0}));
    EXPECT_TRUE(result.accountEventLog().events().empty());
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 1000);
}
TEST(FinancingTest, NegativeCashPaysBorrowingCostBeforeNextExecution) {
    auto cfg = config();
    cfg.financing.borrowing_rate = .365;
    Script strategy{{{0,{2}}, {1,{0}}}};
    const auto market = data({20,20,20}, {0,1,4});
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market);
    ASSERT_EQ(result.fills().size(), 2u);
    ASSERT_EQ(result.accountEventLog().events().size(), 1u);
    const auto& event = result.accountEventLog().events()[0];
    EXPECT_EQ(event.type(), AccountEventType::BORROWING_COST);
    EXPECT_EQ(event.barIndex(), 2u);
    EXPECT_NEAR(event.amount(), -3, 1e-12); // -1000 carried for three days.
    EXPECT_NEAR(result.finalValuation().cash, 997, 1e-9);
    EXPECT_NEAR(result.finalValuation().net_pnl, -3, 1e-9);
    expectReplay(result, universe(), market, 1000);
}
TEST(FinancingTest, ShortBorrowUsesCarriedPositionAndPreviousClose) {
    auto cfg = config();
    cfg.financing.short_borrow_rate = .365;
    Script strategy{{{0,{-1}}, {1,{0}}}};
    const auto market = data({20,20,20}, {0,1,4});
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market);
    ASSERT_EQ(result.accountEventLog().events().size(), 1u);
    const auto& event = result.accountEventLog().events()[0];
    EXPECT_EQ(event.type(), AccountEventType::SHORT_BORROW_FEE);
    EXPECT_EQ(event.instrument(), kSlot);
    EXPECT_NEAR(event.amount(), -3, 1e-12);
    EXPECT_NEAR(result.finalValuation().cash, 997, 1e-9);
    expectReplay(result, universe(), market, 1000);
}
TEST(FinancingTest, DividendsUseCarriedLongOrShortBeforeOpenTrades) {
    auto cfg = config();
    cfg.financing.dividends = {{kSlot, kStart + std::chrono::days{2}, 2}};
    for (double direction : {1.0, -1.0}) {
        Script strategy{{{0,{direction}}, {1,{0}}}};
        const auto result = BacktestEngine{cfg}.run(strategy, universe(), data());
        ASSERT_EQ(result.accountEventLog().events().size(), 1u);
        const auto& event = result.accountEventLog().events()[0];
        EXPECT_EQ(event.type(), AccountEventType::DIVIDEND);
        EXPECT_NEAR(event.amount(), direction * 20, 1e-12);
        EXPECT_NEAR(result.finalValuation().equity, 1000 + direction * 20, 1e-9);
        EXPECT_DOUBLE_EQ(result.finalValuation().realized_pnl, 0);
        EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 0);
        expectReplay(result, universe(), data(), 1000);
    }
    // Buying at the payment open earns no dividend in this explicit schedule model.
    Script newcomer{{{1,{1}}}};
    const auto result = BacktestEngine{cfg}.run(newcomer, universe(), data());
    EXPECT_TRUE(result.accountEventLog().events().empty());
}
TEST(FinancingTest, DividendsAreAvailableToCashOnlyExecutionAtSameOpen) {
    auto cfg = config();
    cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    cfg.financing.dividends = {{kSlot, kStart + std::chrono::days{2}, 10}};
    Script strategy{{{0,{1}}, {1,{1.1}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), data());
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_TRUE(result.rejections().empty());
    EXPECT_NEAR(result.fills()[1].quantity(), 1, 1e-12);
    EXPECT_NEAR(result.finalValuation().cash, 0, 1e-9);
    EXPECT_NEAR(result.finalValuation().equity, 1100, 1e-9);
}
TEST(FinancingTest, PartialFillsAndFinancingReplayAndRunsAreIndependent) {
    auto cfg = config();
    cfg.financing.cash_interest_rate = .0365;
    cfg.financing.short_borrow_rate = .365;
    cfg.financing.dividends = {{kSlot, kStart + std::chrono::days{3}, 1}};
    const auto engine = BacktestEngine{cfg};
    Script first{{{0,{-1}}}}, second = first;
    const auto model = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2},
                                     PreviousBarVolumeParticipation{.1}};
    const auto a = engine.run(first, universe(), data(), model);
    const auto b = engine.run(second, universe(), data(), model);
    ASSERT_EQ(a.fills().size(), 4u);
    ASSERT_EQ(a.accountEventLog().events().size(), b.accountEventLog().events().size());
    ASSERT_FALSE(a.accountEventLog().events().empty());
    for (std::size_t i = 0; i < a.accountEventLog().events().size(); ++i)
        EXPECT_DOUBLE_EQ(a.accountEventLog().events()[i].amount(), b.accountEventLog().events()[i].amount());
    for (std::size_t i = 0; i < a.numBars(); ++i)
        EXPECT_DOUBLE_EQ(a.equityCurve()[i], b.equityCurve()[i]);
    expectReplay(a, universe(), data(), 1000);
}
TEST(FinancingTest, InvalidConfigurationAndSchedulesFailEarly) {
    for (double bad : {-1.0, std::numeric_limits<double>::infinity(),
                        std::numeric_limits<double>::quiet_NaN()}) {
        auto cfg = config();
        cfg.financing.cash_interest_rate = bad;
        EXPECT_THROW(BacktestEngine{cfg}, std::invalid_argument);
        cfg = config(); cfg.financing.borrowing_rate = bad;
        EXPECT_THROW(BacktestEngine{cfg}, std::invalid_argument);
        cfg = config(); cfg.financing.short_borrow_rate = bad;
        EXPECT_THROW(BacktestEngine{cfg}, std::invalid_argument);
    }
    auto cfg = config(); cfg.financing.day_count_basis = 0;
    EXPECT_THROW(BacktestEngine{cfg}, std::invalid_argument);
    cfg = config(); cfg.financing.dividends = {{kSlot, kStart, -1}};
    EXPECT_THROW(BacktestEngine{cfg}, std::invalid_argument);
    cfg.financing.dividends = {{kSlot, kStart + std::chrono::days{99}, 1}};
    Script strategy;
    EXPECT_THROW((void)BacktestEngine{cfg}.run(strategy, universe(), data()), std::invalid_argument);
    cfg.financing.dividends = {{InstrumentIndex{5}, kStart, 1}};
    EXPECT_THROW((void)BacktestEngine{cfg}.run(strategy, universe(), data()), std::out_of_range);
    cfg.financing.dividends = {{kSlot, kStart, 1}};
    EXPECT_THROW((void)BacktestEngine{cfg}.run(strategy, universe({"OPT"}),
        data({20,20,20,20,20},{0,1,2,3,4},{"OPT"})), std::invalid_argument);
}
TEST(FinancingTest, AccountEventsHaveStrongExceptionGuaranteeAndDoNotChangePositionBasis) {
    auto a = account();
    a.applyFill(fill(2));
    a.applyEvent(AccountEvent{AccountEventType::DIVIDEND, 4, kStart, 0, kSlot});
    EXPECT_DOUBLE_EQ(a.cash(), 804);
    EXPECT_DOUBLE_EQ(a.position(kSlot).quantity(), 2);
    EXPECT_DOUBLE_EQ(a.position(kSlot).averagePrice(), 100);
    EXPECT_DOUBLE_EQ(a.realizedPnL(), 0);
    EXPECT_DOUBLE_EQ(a.totalFees(), 0);
    EXPECT_THROW(a.applyEvent(AccountEvent{AccountEventType::DIVIDEND, 4, kStart, 0,
                                          InstrumentIndex{9}}), std::out_of_range);
    EXPECT_DOUBLE_EQ(a.cash(), 804);
    EXPECT_DOUBLE_EQ(a.accountEventPnL(), 4);
    auto huge = account(std::numeric_limits<double>::max());
    EXPECT_THROW(huge.applyEvent(AccountEvent{AccountEventType::CASH_INTEREST,
                 std::numeric_limits<double>::max(), kStart, 0}), std::overflow_error);
    EXPECT_DOUBLE_EQ(huge.cash(), std::numeric_limits<double>::max());
    EXPECT_DOUBLE_EQ(huge.accountEventPnL(), 0);
}
TEST(FinancingTest, EventValidationAndFinancingOverflow) {
    EXPECT_THROW((AccountEvent{AccountEventType::CASH_INTEREST,-1,kStart,0}), std::invalid_argument);
    EXPECT_THROW((AccountEvent{AccountEventType::BORROWING_COST,1,kStart,0}), std::invalid_argument);
    EXPECT_THROW((AccountEvent{AccountEventType::SHORT_BORROW_FEE,-1,kStart,0}), std::invalid_argument);
    EXPECT_THROW((AccountEvent{AccountEventType::DIVIDEND,1,kStart,0}), std::invalid_argument);
    EXPECT_THROW((AccountEvent{AccountEventType::CASH_INTEREST,0,kStart,0}), std::invalid_argument);
    auto cfg = config(std::numeric_limits<double>::max());
    cfg.financing.cash_interest_rate = std::numeric_limits<double>::max();
    Script strategy;
    EXPECT_THROW((void)BacktestEngine{cfg}.run(strategy, universe(), data()), std::overflow_error);
}
TEST(FinancingTest, DisabledFeaturesPreserveEmptyEventLog) {
    Script strategy{{{0,{-1}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data(), partial());
    EXPECT_TRUE(result.accountEventLog().events().empty());
    EXPECT_DOUBLE_EQ(result.finalValuation().account_event_pnl, 0);
    EXPECT_DOUBLE_EQ(result.finalValuation().equity, 1000);
}

TEST(FinancingTest, ShortBorrowIgnoresCurrentPriceAndDoesNotChargeOptionShorts) {
    FinancingConfig cfg;
    cfg.short_borrow_rate = .365;
    const FinancingModel model{cfg};
    auto a = account();
    a.applyFill(fill(-10));
    const auto market = data({20,20,20}, {0,1,4}, {"EQ"}, 100, {100,120,500});
    const auto events = model.events(a, market, universe(), 2);
    ASSERT_EQ(events.size(), 1u);
    EXPECT_NEAR(events[0].amount(), -3.6, 1e-12); // 10 * previous close 120 * .001 * 3
    const auto option_universe = universe({"OPT"});
    auto options = Account::forUniverse(10000, option_universe);
    options.applyFill(fill(-1));
    EXPECT_TRUE(model.events(options,
        data({20,20,20}, {0,1,4}, {"OPT"}), option_universe, 2).empty());
}
TEST(FinancingTest, CashInterestAndShortBorrowUseSamePreEventSnapshot) {
    FinancingConfig cfg;
    cfg.cash_interest_rate = .365;
    cfg.short_borrow_rate = .365;
    auto a = account();
    a.applyFill(fill(-10)); // cash 2000, short market value -1000
    const auto events = FinancingModel{cfg}.events(a, data(), universe(), 1);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_NEAR(events[0].amount(), 2, 1e-12);
    EXPECT_NEAR(events[1].amount(), -1, 1e-12);
    EXPECT_DOUBLE_EQ(a.cash(), 2000); // pure event generation
}
TEST(LiquidityTest, RepeatedPartialRunsDoNotShareConsumedBudget) {
    const auto model = partial();
    const auto engine = BacktestEngine{config()};
    Script first{{{0,{1}}}}, second = first;
    const auto a = engine.run(first, universe(), data(), model);
    const auto b = engine.run(second, universe(), data(), model);
    ASSERT_EQ(a.fills().size(), b.fills().size());
    ASSERT_EQ(a.fills().size(), 4u);
    for (std::size_t i = 0; i < a.fills().size(); ++i) {
        EXPECT_DOUBLE_EQ(a.fills()[i].quantity(), b.fills()[i].quantity());
        EXPECT_EQ(a.fills()[i].orderId(), b.fills()[i].orderId());
    }
}

namespace {
struct QuantitySlippage {
    double executionPrice(double price, double quantity) const {
        return price + quantity; // Makes use of requested partial quantity observable.
    }
};
struct QuantityCommission {
    double calculate(double price, double quantity, double multiplier) const {
        return quantity * quantity * price * multiplier * .0001;
    }
};
}
TEST(LiquidityTest, QuantityDependentPoliciesSeePartialSizeAndContractMultiplier) {
    const auto instruments = universe({"OPT"});
    PendingOrderBook book{instruments};
    book.submit(MarketOrder{OrderId{1}, kSlot, 10}, 0);
    const auto market = data({25,25,25}, {0,1,2}, {"OPT"});
    const auto model = ExecutionModel{QuantitySlippage{}, QuantityCommission{},
                                     PreviousBarVolumeParticipation{.1}};
    const auto fills = model.execute(book, market, instruments, 1);
    ASSERT_EQ(fills.size(), 1u);
    EXPECT_DOUBLE_EQ(fills[0].quantity(), 2.5);
    EXPECT_DOUBLE_EQ(fills[0].price(), 102.5);
    EXPECT_NEAR(fills[0].fee(), 6.40625, 1e-12);
    const auto quote = model.quote(book.orders()[0], 2.5, market, instruments, 1);
    EXPECT_DOUBLE_EQ(quote.price(), fills[0].price());
    EXPECT_DOUBLE_EQ(quote.fee(), fills[0].fee());
}
