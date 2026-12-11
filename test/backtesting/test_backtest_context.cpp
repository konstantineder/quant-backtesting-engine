#include "strategy/strategy_context.hpp"
#include "analytics/account_valuator.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include "backtesting/backtest_engine.hpp"
#include "execution/slippage/no_slippage.hpp"
#include "execution/commission/no_commission.hpp"
#include <gtest/gtest.h>

namespace {

std::vector<Date> makeDates(std::size_t n) {
    std::vector<Date> dates;
    dates.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        dates.push_back(
            std::chrono::sys_days{std::chrono::year{2024} / 1 / 1} +
            std::chrono::days{static_cast<int>(i)}
        );
    }
    return dates;
}

HistoricalMarketData makeMarketData() {
    const Eigen::Index rows = 5;
    const Eigen::Index cols = 2;

    OHLCVData data;
    data.open = MarketMatrix::Constant(rows, cols, 100.0);
    data.high = MarketMatrix::Constant(rows, cols, 110.0);
    data.low = MarketMatrix::Constant(rows, cols, 90.0);
    data.close = MarketMatrix::Constant(rows, cols, 105.0);
    data.volume = MarketMatrix::Constant(rows, cols, 1000.0);

    for (Eigen::Index t = 0; t < rows; ++t) {
        for (Eigen::Index i = 0; i < cols; ++i) {
            data.close(t, i) = 100.0 + static_cast<double>(t);
        }
    }

    return HistoricalMarketData(
        makeDates(5),
        {"AAPL", "MSFT"},
        data
    );
}

} // namespace

TEST(StrategyContextTest, CurrentBarMatchesCurrentIndex) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 2);

    EXPECT_DOUBLE_EQ(context.close(0, 0), 102.0);
}

TEST(StrategyContextTest, HistoricalBarLooksIntoThePast) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 3);

    EXPECT_DOUBLE_EQ(context.close(0, 0), 103.0);
    EXPECT_DOUBLE_EQ(context.close(0, 1), 102.0);
    EXPECT_DOUBLE_EQ(context.close(0, 3), 100.0);
}

TEST(StrategyContextTest, LookbackNeverReturnsFutureData) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 0);

    EXPECT_DOUBLE_EQ(context.close(0, 0), 100.0);
    EXPECT_THROW(context.close(0, 1), std::out_of_range);
}

TEST(StrategyContextTest, BarByInstrumentId) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 1);

    const Bar bar = context.bar("MSFT", 1);
    EXPECT_DOUBLE_EQ(bar.close, 100.0);
}

TEST(StrategyContextTest, CurrentDateMatchesCurrentIndex) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 2);

    EXPECT_EQ(context.currentDate(), market_data.date(2));
}

TEST(StrategyContextTest, OutOfRangeCurrentIndexThrows) {
    HistoricalMarketData market_data = makeMarketData();

    EXPECT_THROW(
        StrategyContext(market_data, 5),
        std::out_of_range
    );
}

TEST(StrategyContextTest, UnknownInstrumentThrows) {
    HistoricalMarketData market_data = makeMarketData();
    StrategyContext context(market_data, 2);

    EXPECT_THROW(context.bar("UNKNOWN", 0), std::out_of_range);
}

TEST(StrategyContextTest, MarketOnlyContextRejectsPortfolioQueries) {
    const auto data = makeMarketData();
    const StrategyContext context{data, 0};
    EXPECT_FALSE(context.hasTradingState());
    EXPECT_THROW((void)context.cash(), std::logic_error);
    EXPECT_THROW((void)context.equity(), std::logic_error);
    EXPECT_THROW((void)context.positionQuantity(0), std::logic_error);
    EXPECT_THROW((void)context.averageEntryPrice(0), std::logic_error);
    EXPECT_THROW((void)context.pendingQuantity(0), std::logic_error);
    EXPECT_THROW((void)context.inPosition(), std::logic_error);
}

namespace {
InstrumentUniverse registerUniverse(InstrumentRegistry& registry) {
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    registry.registerInstrument(Equity{"MSFT", "MSFT"});
    return InstrumentUniverse::fromInstrumentIds(std::vector<std::string>{"AAPL", "MSFT"}, registry);
}

class PortfolioContextTest : public testing::Test {
protected:
    HistoricalMarketData data = makeMarketData();
    InstrumentRegistry registry;
    InstrumentUniverse universe = registerUniverse(registry);
    Account account = Account::forUniverse(1000., universe);
    PendingOrderBook pending{universe};
    AccountValuation valuation;

    void value() { valuation = AccountValuator{}.evaluateWithPrices(account, std::vector<double>{102., 102.}); }
};
} // namespace

TEST_F(PortfolioContextTest, ExposesSettledPositionsEntryPricesValuationAndPendingSeparately) {
    account.applyFill(Fill{OrderId{1}, InstrumentIndex{0}, 2., 100., 1., data.date(1), 1});
    account.applyFill(Fill{OrderId{2}, InstrumentIndex{1}, -2., 150., 2., data.date(1), 1});
    pending.submit(MarketOrder{OrderId{3}, InstrumentIndex{0}, 3.}, 1);
    pending.submit(MarketOrder{OrderId{4}, InstrumentIndex{1}, -4.}, 1);
    value();
    const StrategyContext context{data, 2, account, valuation, pending};
    EXPECT_TRUE(context.hasTradingState());
    EXPECT_TRUE(context.inPosition()); // Net quantity is zero, but both legs are held.
    EXPECT_TRUE(context.inPosition(0));
    EXPECT_TRUE(context.inPosition(1));
    EXPECT_DOUBLE_EQ(context.positionQuantity(0), 2.);
    EXPECT_DOUBLE_EQ(context.positionQuantity(1), -2.);
    EXPECT_DOUBLE_EQ(context.averageEntryPrice(0), 100.);
    EXPECT_DOUBLE_EQ(context.averageEntryPrice(1), 150.);
    EXPECT_DOUBLE_EQ(context.pendingQuantity(0), 3.);
    EXPECT_DOUBLE_EQ(context.pendingQuantity(1), -4.);
    EXPECT_DOUBLE_EQ(context.cash(), 1097.);
    EXPECT_DOUBLE_EQ(context.equity(), 1097.);
    EXPECT_THROW((void)context.positionQuantity(2), std::out_of_range);
    EXPECT_THROW((void)context.averageEntryPrice(2), std::out_of_range);
    EXPECT_THROW((void)context.pendingQuantity(2), std::out_of_range);
    EXPECT_THROW((void)context.inPosition(2), std::out_of_range);
}

TEST_F(PortfolioContextTest, PendingOrdersDoNotCountAsSettledPositions) {
    pending.submit(MarketOrder{OrderId{1}, InstrumentIndex{0}, 3.}, 0);
    value();
    const StrategyContext context{data, 1, account, valuation, pending};
    EXPECT_FALSE(context.inPosition());
    EXPECT_FALSE(context.inPosition(0));
    EXPECT_DOUBLE_EQ(context.averageEntryPrice(0), 0.);
    EXPECT_DOUBLE_EQ(context.pendingQuantity(0), 3.);
    SmaCrossoverStrategy strategy{0, 1, 2};
    EXPECT_FALSE(strategy.onBar(context)); // Rising prices; entry already working.
}

TEST_F(PortfolioContextTest, SmaEmitsExitForHeldPositionWhenSignalTurnsFlat) {
    account.applyFill(Fill{OrderId{1}, InstrumentIndex{0}, 2., 100., 0., data.date(0), 0});
    value();
    const StrategyContext context{data, 2, account, valuation, pending};
    SmaCrossoverStrategy strategy{0, 1, 2};
    EXPECT_FALSE(strategy.onBar(context)); // Already long while prices rise.
    // At bar zero a two-bar SMA warms up; use equal prices to create a flat signal.
    auto bars = OHLCVData{MarketMatrix::Constant(2, 2, 100.), MarketMatrix::Constant(2, 2, 100.),
        MarketMatrix::Constant(2, 2, 100.), MarketMatrix::Constant(2, 2, 100.), MarketMatrix::Constant(2, 2, 1.)};
    const HistoricalMarketData flat{makeDates(2), {"AAPL", "MSFT"}, std::move(bars)};
    const auto decision = strategy.onBar(StrategyContext{flat, 1, account, valuation, pending});
    ASSERT_TRUE(decision);
    const auto& weights = std::get<TargetWeights>(*decision);
    EXPECT_DOUBLE_EQ(weights[0], 0.);
    EXPECT_DOUBLE_EQ(weights[1], 0.);
}

TEST_F(PortfolioContextTest, RejectsAccountWithDifferentUniverseSize) {
    const Account wrong{1000., {account.spec(InstrumentIndex{0})}};
    EXPECT_THROW((void)StrategyContext(data, 0, wrong, valuation, pending), std::invalid_argument);
}

TEST_F(PortfolioContextTest, EnginePassesSettledFillsAndResidualPendingAtTheClose) {
    struct Probe {
        std::vector<double> held, pending, cash, equity;
        StrategyDecision onBar(const StrategyContext& context) {
            held.push_back(context.positionQuantity(0));
            pending.push_back(context.pendingQuantity(0));
            cash.push_back(context.cash());
            equity.push_back(context.equity());
            if (context.currentIndex() == 0) return PortfolioTarget{TargetQuantities{3., 0.}};
            return std::nullopt;
        }
    } probe;
    const ExecutionModel model{NoSlippage{}, NoCommission{}, PreviousBarVolumeParticipation{.001}};
    const auto result = BacktestEngine{BacktestConfig{1000.}}.run(probe, universe, data, model);
    EXPECT_EQ(probe.held, (std::vector<double>{0., 1., 2., 3., 3.}));
    EXPECT_EQ(probe.pending, (std::vector<double>{0., 2., 1., 0., 0.}));
    EXPECT_EQ(probe.cash, (std::vector<double>{1000., 900., 800., 700., 700.}));
    EXPECT_EQ(probe.equity, (std::vector<double>{1000., 1001., 1004., 1009., 1012.}));
    ASSERT_EQ(result.fills().size(), 3u);
}
