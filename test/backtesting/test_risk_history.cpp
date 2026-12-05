#include "backtesting/backtest_engine.hpp"
#include "execution/liquidity_policy.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

const Date kStart = std::chrono::sys_days{std::chrono::year{2024}/1/1};

struct Series {
    std::vector<double> open;
    std::vector<double> close;
};
const Series kFlat{{100,100,100,100,100}, {100,100,100,100,100}};

const InstrumentRegistry& registry() {
    static const auto result = [] {
        InstrumentRegistry reg;
        reg.registerInstrument(Equity{"EQ", "EQ"});
        reg.registerInstrument(Equity{"OTHER", "OTHER"});
        reg.registerInstrument(EuropeanOption{"OPT", "EQ", 100, kStart,
            kStart + std::chrono::days{365}, OptionType::CALL, 100});
        return reg;
    }();
    return result;
}
InstrumentUniverse universe(const std::vector<std::string>& ids = {"EQ"}) {
    return InstrumentUniverse::fromInstrumentIds(ids, registry());
}
HistoricalMarketData market(const std::vector<Series>& series = {kFlat},
                           const std::vector<std::string>& ids = {"EQ"}) {
    const auto rows = static_cast<Eigen::Index>(series.front().open.size());
    const auto cols = static_cast<Eigen::Index>(series.size());
    OHLCVData ohlcv;
    ohlcv.open = MarketMatrix::Zero(rows, cols);
    ohlcv.close = MarketMatrix::Zero(rows, cols);
    ohlcv.high = MarketMatrix::Zero(rows, cols);
    ohlcv.low = MarketMatrix::Zero(rows, cols);
    ohlcv.volume = MarketMatrix::Constant(rows, cols, 20);
    std::vector<Date> dates;
    for (Eigen::Index bar = 0; bar < rows; ++bar) {
        dates.push_back(kStart + std::chrono::days{bar});
        for (Eigen::Index slot = 0; slot < cols; ++slot) {
            const double open = series[slot].open[bar];
            const double close = series[slot].close[bar];
            ohlcv.open(bar, slot) = open;
            ohlcv.close(bar, slot) = close;
            ohlcv.high(bar, slot) = std::max(open, close);
            ohlcv.low(bar, slot) = std::min(open, close);
        }
    }
    return HistoricalMarketData{std::move(dates), ids, std::move(ohlcv)};
}
class Script {
public:
    using Decisions = std::map<std::size_t, std::vector<double>>;
    explicit Script(Decisions decisions = {}) : decisions_(std::move(decisions)) {}
    StrategyDecision onBar(const StrategyContext& context) {
        TargetWeights out;
        const auto it = decisions_.find(context.currentIndex());
        if (it == decisions_.end()) return std::nullopt;
        out = TargetWeights{it->second};
        return PortfolioTarget{std::move(out)};
    }
private:
    Decisions decisions_;
};
BacktestConfig config() {
    BacktestConfig result;
    result.initial_cash = 1000;
    return result;
}

void expectAligned(const BacktestResult& result, const HistoricalMarketData& data) {
    ASSERT_EQ(result.riskHistory().size(), data.numDates());
    ASSERT_EQ(result.riskHistory().size(), result.equityCurve().size());
    ASSERT_EQ(result.riskHistory().size(), result.dates().size());
    for (std::size_t bar = 0; bar < result.numBars(); ++bar) {
        EXPECT_EQ(result.dates()[bar], data.date(bar));
    }
}

void expectRisk(const PortfolioRisk& risk, double long_value,
                double short_value, double equity) {
    EXPECT_NEAR(risk.long_exposure, long_value, 1e-9);
    EXPECT_NEAR(risk.short_exposure, short_value, 1e-9);
    EXPECT_NEAR(risk.gross_exposure, long_value + short_value, 1e-9);
    EXPECT_NEAR(risk.net_exposure, long_value - short_value, 1e-9);
    ASSERT_TRUE(risk.gross_leverage.has_value());
    ASSERT_TRUE(risk.net_exposure_ratio.has_value());
    EXPECT_NEAR(*risk.gross_leverage, (long_value + short_value) / equity, 1e-12);
    EXPECT_NEAR(*risk.net_exposure_ratio, (long_value - short_value) / equity, 1e-12);
}
} // namespace

TEST(RiskHistoryTest, PassiveStrategyHasOneZeroSnapshotPerBar) {
    Script strategy;
    const auto data = market();
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    for (const auto& risk : result.riskHistory()) expectRisk(risk, 0, 0, 1000);
}

TEST(RiskHistoryTest, PendingOrderHasNoExposureAndFillIsMarkedAtCurrentClose) {
    Script strategy{{{0, {1}}}};
    const auto data = market({Series{{98,102,106,108,109}, {100,105,110,107,112}}});
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_EQ(result.fills()[0].barIndex(), 1u);
    expectRisk(result.riskHistory()[0], 0, 0, 1000);
    // Ten units bought at 102: cash -20; each snapshot uses its own CLOSE.
    const std::vector<double> values{0,1050,1100,1070,1120};
    const std::vector<double> equities{1000,1030,1080,1050,1100};
    for (std::size_t bar = 1; bar < values.size(); ++bar) {
        EXPECT_NEAR(result.equityCurve()[bar], equities[bar], 1e-9);
        expectRisk(result.riskHistory()[bar], values[bar], 0, equities[bar]);
    }
    EXPECT_NEAR(result.riskHistory().back().net_exposure,
                result.finalValuation().position_market_value, 1e-9);
}

TEST(RiskHistoryTest, PartialFillsCountOnlyExecutedQuantities) {
    Script strategy{{{0, {1}}}};
    const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                         PreviousBarVolumeParticipation{0.1}};
    const auto data = market();
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data, execution);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 4u);
    // Two units execute per bar; the original ten-unit target remains pending.
    for (std::size_t bar = 0; bar < 5; ++bar)
        expectRisk(result.riskHistory()[bar], 200.0 * bar, 0, 1000);
}

TEST(RiskHistoryTest, FlatteningClearsExposureAfterPartialFillAndCancellation) {
    Script strategy{{{0, {1}}, {1, {0}}}};
    const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                         PreviousBarVolumeParticipation{0.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    expectRisk(result.riskHistory()[0], 0, 0, 1000);
    expectRisk(result.riskHistory()[1], 200, 0, 1000);
    for (std::size_t bar = 2; bar < 5; ++bar)
        expectRisk(result.riskHistory()[bar], 0, 0, 1000);
}

TEST(RiskHistoryTest, AggregatesLongAndShortPositionsWithoutNettingGrossExposure) {
    Script strategy{{{0, {1.5, -0.5}}}};
    const auto data = market({kFlat, kFlat}, {"EQ", "OTHER"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ", "OTHER"}), data);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    expectRisk(result.riskHistory()[0], 0, 0, 1000);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectRisk(result.riskHistory()[bar], 1500, 500, 1000);
}

TEST(RiskHistoryTest, PremiumMarketValueIncludesContractMultiplier) {
    Script strategy{{{0, {0.5}}}};
    const auto data = market({kFlat}, {"OPT"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"OPT"}), data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_NEAR(result.fills()[0].quantity(), .05, 1e-12);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectRisk(result.riskHistory()[bar], 500, 0, 1000);
}

TEST(RiskHistoryTest, FinancingChangesLeverageThroughEquity) {
    auto cfg = config();
    cfg.financing.borrowing_rate = .365; // 0.1% per calendar day.
    Script strategy{{{0, {2}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
    ASSERT_EQ(result.riskHistory().size(), 5u);
    expectRisk(result.riskHistory()[0], 0, 0, 1000);
    expectRisk(result.riskHistory()[1], 2000, 0, 1000);
    // -1000 cash is carried to bar 2, then charged interest of 1.
    EXPECT_NEAR(result.equityCurve()[2], 999, 1e-9);
    expectRisk(result.riskHistory()[2], 2000, 0, 999);
    EXPECT_GT(*result.riskHistory()[2].gross_leverage,
              *result.riskHistory()[1].gross_leverage);
}

TEST(RiskHistoryTest, RejectedOrderNeverCreatesExposure) {
    auto cfg = config();
    cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    Script strategy{{{0, {2}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
    ASSERT_EQ(result.rejections().size(), 1u);
    EXPECT_TRUE(result.fills().empty());
    ASSERT_EQ(result.riskHistory().size(), 5u);
    for (const auto& risk : result.riskHistory()) expectRisk(risk, 0, 0, 1000);
}

TEST(RiskHistoryTest, SingleBarRunIncludesRiskWithoutExecutingFinalOrder) {
    Script strategy{{{0, {1}}}};
    const auto data = market({Series{{100}, {100}}});
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 1u);
    EXPECT_TRUE(result.fills().empty());
    expectRisk(result.riskHistory()[0], 0, 0, 1000);
}

TEST(RiskHistoryTest, RepeatedRunsDoNotAccumulateSnapshots) {
    const BacktestEngine engine{config()};
    Script long_strategy{{{0, {1}}}};
    Script passive;
    const auto first = engine.run(long_strategy, universe(), market());
    const auto second = engine.run(passive, universe(), market());
    ASSERT_EQ(first.riskHistory().size(), 5u);
    ASSERT_EQ(second.riskHistory().size(), 5u);
    for (const auto& risk : second.riskHistory()) expectRisk(risk, 0, 0, 1000);
    expectRisk(first.riskHistory().back(), 1000, 0, 1000);
}

TEST(RiskHistoryResultTest, LegacyAndDefaultConstructionAllowOmittedHistory) {
    const BacktestResult empty;
    EXPECT_TRUE(empty.riskHistory().empty());
    const BacktestResult legacy{{kStart}, {1000}, ExecutionLog{}, AccountValuation{}};
    EXPECT_EQ(legacy.numBars(), 1u);
    EXPECT_TRUE(legacy.riskHistory().empty());
}

TEST(RiskHistoryResultTest, PreservesSuppliedSnapshots) {
    PortfolioRisk first;
    first.gross_exposure = 200;
    first.gross_leverage = .2;
    PortfolioRisk second;
    second.short_exposure = 400;
    second.gross_exposure = 400;
    second.net_exposure = -400;
    const BacktestResult result{{kStart, kStart + std::chrono::days{1}}, {1000, 1000},
        ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {}, {first, second}};
    ASSERT_EQ(result.riskHistory().size(), 2u);
    EXPECT_DOUBLE_EQ(result.riskHistory()[0].gross_exposure, 200);
    ASSERT_TRUE(result.riskHistory()[0].gross_leverage.has_value());
    EXPECT_DOUBLE_EQ(*result.riskHistory()[0].gross_leverage, .2);
    EXPECT_DOUBLE_EQ(result.riskHistory()[1].short_exposure, 400);
    EXPECT_DOUBLE_EQ(result.riskHistory()[1].net_exposure, -400);
}

TEST(RiskHistoryResultTest, RejectsNonemptyHistoryWithWrongLength) {
    for (std::size_t count : {1u, 3u}) {
        EXPECT_THROW((BacktestResult{{kStart, kStart + std::chrono::days{1}}, {1000,1000},
            ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {},
            std::vector<PortfolioRisk>(count)}), std::invalid_argument);
    }
    EXPECT_THROW((BacktestResult{{}, {}, ExecutionLog{}, AccountValuation{},
        TRADING_DAYS_PER_YEAR, {}, {}, std::vector<PortfolioRisk>(1)}),
        std::invalid_argument);
}

namespace {

void expectConcentration(const PortfolioRisk& snapshot,
                         std::size_t count, double largest, double herfindahl) {
    EXPECT_EQ(snapshot.nonzero_market_value_positions, count);
    ASSERT_TRUE(snapshot.largest_position_share.has_value());
    ASSERT_TRUE(snapshot.herfindahl_index.has_value());
    EXPECT_NEAR(*snapshot.largest_position_share, largest, 1e-12);
    EXPECT_NEAR(*snapshot.herfindahl_index, herfindahl, 1e-12);
}
void expectFlat(const PortfolioRisk& snapshot) {
    EXPECT_EQ(snapshot.nonzero_market_value_positions, 0u);
    EXPECT_FALSE(snapshot.largest_position_share.has_value());
    EXPECT_FALSE(snapshot.herfindahl_index.has_value());
}
} // namespace

TEST(ConcentrationHistoryTest, PassiveStrategyHasEmptyConcentrationPerBar) {
    Script strategy;
    const auto data = market();
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    for (const auto& snapshot : result.riskHistory()) expectFlat(snapshot);
}

TEST(ConcentrationHistoryTest, SingleLongOrShortCountsOnlyAfterExecution) {
    for (double direction : {1.0, -1.0}) {
        Script strategy{{{0,{direction}}}};
        const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
        ASSERT_EQ(result.riskHistory().size(), 5u);
        expectFlat(result.riskHistory()[0]);
        for (std::size_t bar = 1; bar < 5; ++bar)
            expectConcentration(result.riskHistory()[bar], 1, 1, 1);
    }
}

TEST(ConcentrationHistoryTest, EqualLongShortAndUnequalWeightsHaveExpectedConcentration) {
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    for (const auto& weights : {std::vector<double>{.5,.5}, std::vector<double>{.5,-.5},
                                std::vector<double>{.75,.25}}) {
        Script strategy{{{0,weights}}};
        const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}), data);
        expectAligned(result, data);
        ASSERT_EQ(result.riskHistory().size(), 5u);
        const bool unequal = weights[0] == .75;
        for (std::size_t bar = 1; bar < 5; ++bar)
            expectConcentration(result.riskHistory()[bar], 2,
                                unequal ? .75 : .5, unequal ? .625 : .5);
    }
}

TEST(ConcentrationHistoryTest, ClosePriceChangesAffectConcentrationWithoutNewTrades) {
    Script strategy{{{0,{.5,.5}}}};
    const Series rising{{100,100,100,100,100}, {100,100,300,100,100}};
    const auto data = market({rising,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.fills().size(), 2u);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    expectConcentration(result.riskHistory()[1], 2, .5, .5);
    expectConcentration(result.riskHistory()[2], 2, .75, .625);
    expectConcentration(result.riskHistory()[3], 2, .5, .5);
}

TEST(ConcentrationHistoryTest, PartialFillsUseExecutedPositionsRatherThanTargets) {
    Script strategy{{{0,{.75,.25}}}};
    const auto model = ExecutionModel{NoSlippage{}, NoCommission{},
                                     PreviousBarVolumeParticipation{.1}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}), data, model);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    expectFlat(result.riskHistory()[0]);
    // Holdings progress from {2,2} to {4,2.5}, {6,2.5}, {7.5,2.5}.
    expectConcentration(result.riskHistory()[1], 2, .5, .5);
    expectConcentration(result.riskHistory()[2], 2, 8.0/13, 89.0/169);
    expectConcentration(result.riskHistory()[3], 2, 12.0/17, 169.0/289);
    expectConcentration(result.riskHistory()[4], 2, .75, .625);
}

TEST(ConcentrationHistoryTest, ClosingPositionsClearsReusedMarketValueBuffer) {
    Script strategy{{{0,{.5,.5}}, {1,{0,.5}}, {2,{0,0}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    expectConcentration(result.riskHistory()[1], 2, .5, .5);
    expectConcentration(result.riskHistory()[2], 1, 1, 1);
    expectFlat(result.riskHistory()[3]);
    expectFlat(result.riskHistory()[4]);
}

TEST(ConcentrationHistoryTest, RejectedOrderDoesNotContribute) {
    auto cfg = config();
    cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    Script strategy{{{0,{.7,.6}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{cfg}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.rejections().size(), 1u);
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectConcentration(result.riskHistory()[bar], 1, 1, 1);
}

TEST(ConcentrationHistoryTest, EquityAndOptionUseMultiplierAdjustedMarketValues) {
    Script strategy{{{0,{.5,.5}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OPT"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OPT"}), data);
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_NEAR(result.fills()[0].quantity(), 5, 1e-12);
    EXPECT_NEAR(result.fills()[1].quantity(), .05, 1e-12);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectConcentration(result.riskHistory()[bar], 2, .5, .5);
}

TEST(ConcentrationHistoryTest, FinancingDoesNotCountCashAsAnotherPosition) {
    auto cfg = config();
    cfg.financing.cash_interest_rate = .365;
    Script strategy{{{0,{.25,.25}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{cfg}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.riskHistory().size(), 5u);
    EXPECT_GT(result.finalValuation().account_event_pnl, 0);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectConcentration(result.riskHistory()[bar], 2, .5, .5);
}

TEST(ConcentrationHistoryTest, SingleBarRunAndRepeatedRunsHaveIndependentHistories) {
    const BacktestEngine engine{config()};
    Script pending{{{0,{1}}}};
    const auto single = engine.run(pending, universe(), market({Series{{100},{100}}}));
    ASSERT_EQ(single.riskHistory().size(), 1u);
    expectFlat(single.riskHistory()[0]);
    Script invested{{{0,{1}}}}, passive;
    const auto a = engine.run(invested, universe(), market());
    const auto b = engine.run(passive, universe(), market());
    ASSERT_EQ(a.riskHistory().size(), 5u);
    ASSERT_EQ(b.riskHistory().size(), 5u);
    expectConcentration(a.riskHistory().back(), 1, 1, 1);
    for (const auto& snapshot : b.riskHistory()) expectFlat(snapshot);
}

TEST(ConcentrationHistoryResultTest, LegacyConstructionOmitsHistory) {
    const BacktestResult empty;
    EXPECT_TRUE(empty.riskHistory().empty());
    const BacktestResult legacy{{kStart}, {1000}, ExecutionLog{}, AccountValuation{}};
    EXPECT_TRUE(legacy.riskHistory().empty());
}

TEST(ConcentrationHistoryResultTest, PreservesSuppliedSnapshots) {
    PortfolioRisk first;
    first.nonzero_market_value_positions = 2;
    first.largest_position_share = .75;
    first.herfindahl_index = .625;
    first.long_exposure = 750;
    first.short_exposure = 250;
    first.gross_exposure = 1000;
    first.net_exposure = 500;
    first.gross_leverage = 1;
    first.net_exposure_ratio = .5;
    const PortfolioRisk second{};
    const BacktestResult result{{kStart,kStart+std::chrono::days{1}}, {1000,1000},
        ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {}, {first,second}};
    ASSERT_EQ(result.riskHistory().size(), 2u);
    expectConcentration(result.riskHistory()[0], 2, .75, .625);
    EXPECT_DOUBLE_EQ(result.riskHistory()[0].long_exposure, 750);
    EXPECT_DOUBLE_EQ(result.riskHistory()[0].short_exposure, 250);
    ASSERT_TRUE(result.riskHistory()[0].gross_leverage.has_value());
    EXPECT_DOUBLE_EQ(*result.riskHistory()[0].gross_leverage, 1);
    expectFlat(result.riskHistory()[1]);
}

TEST(ConcentrationHistoryResultTest, RejectsNonemptyHistoryWithWrongLength) {
    for (std::size_t size : {1u,3u}) {
        EXPECT_THROW((BacktestResult{{kStart,kStart+std::chrono::days{1}}, {1000,1000},
            ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {},
            std::vector<PortfolioRisk>(size)}), std::invalid_argument);
    }
    EXPECT_THROW((BacktestResult{{}, {}, ExecutionLog{}, AccountValuation{},
        TRADING_DAYS_PER_YEAR, {}, {}, std::vector<PortfolioRisk>(1)}),
        std::invalid_argument);
}
