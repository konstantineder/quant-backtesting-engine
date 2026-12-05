#include "backtesting/backtest_engine.hpp"
#include "execution/liquidity_policy.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "execution/commission/proportional_commission.hpp"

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

void expectActivity(const TradingActivitySnapshot& entry, double buy, double sell,
                    double reference_equity) {
    EXPECT_NEAR(entry.buy_notional, buy, 1e-9);
    EXPECT_NEAR(entry.sell_notional, sell, 1e-9);
    EXPECT_NEAR(entry.gross_traded_notional, buy + sell, 1e-9);
    ASSERT_TRUE(entry.turnover.has_value());
    EXPECT_NEAR(*entry.turnover, (buy + sell) / reference_equity, 1e-12);
}
void expectAligned(const BacktestResult& result, const HistoricalMarketData& data) {
    ASSERT_EQ(result.tradingActivityHistory().size(), data.numDates());
    ASSERT_EQ(result.tradingActivityHistory().size(), result.equityCurve().size());
    ASSERT_EQ(result.tradingActivityHistory().size(), result.dates().size());
    for (std::size_t bar = 0; bar < data.numDates(); ++bar)
        EXPECT_EQ(result.dates()[bar], data.date(bar));
}
} // namespace

TEST(TradingActivityHistoryTest, PassiveStrategyHasZeroActivityForEveryBar) {
    Script strategy;
    const auto data = market();
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    for (const auto& entry : result.tradingActivityHistory()) expectActivity(entry, 0, 0, 1000);
}

TEST(TradingActivityHistoryTest, RoundTripUsesExecutionPricesAndPreviousCloseEquity) {
    Script strategy{{{0,{1}}, {2,{0}}}};
    const auto data = market({Series{{98,102,106,108,109}, {100,105,110,107,112}}});
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    // Ten units bought at 102 and sold at 108. Previous closes give equity
    // {1000, 1030, 1080, 1060, 1060}; today's close never changes its denominator.
    const auto history = result.tradingActivityHistory();
    expectActivity(history[0], 0, 0, 1000); // target submitted, not yet executed
    expectActivity(history[1], 1020, 0, 1000);
    expectActivity(history[2], 0, 0, 1030); // HOLD while price changes
    expectActivity(history[3], 0, 1080, 1080);
    expectActivity(history[4], 0, 0, 1060);
}

TEST(TradingActivityHistoryTest, SlippageIsIncludedButCommissionIsNotTradedNotional) {
    Script strategy{{{0,{1}}, {2,{0}}}};
    const auto data = market({Series{{98,102,106,108,109}, {100,105,110,107,112}}});
    const auto model = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data, model);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_GT(result.finalValuation().total_fees, 0);
    expectActivity(result.tradingActivityHistory()[1], 1021.02, 0, 1000);
    // Previous equity includes commissions/slippage already paid on the BUY.
    EXPECT_NEAR(result.equityCurve()[2], 1078.775796, 1e-9);
    expectActivity(result.tradingActivityHistory()[3], 0, 1078.92, 1078.775796);
}

TEST(TradingActivityHistoryTest, ShortRoundTripCountsBothSidesAsPositiveVolume) {
    Script strategy{{{0,{-1}}, {2,{0}}}};
    const auto data = market({Series{{98,102,106,108,109}, {100,105,110,107,112}}});
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    expectActivity(result.tradingActivityHistory()[1], 0, 1020, 1000);
    expectActivity(result.tradingActivityHistory()[3], 1080, 0, 920);
}

TEST(TradingActivityHistoryTest, PartialFillsCountOnlyExecutedQuantityOnEachBar) {
    Script strategy{{{0,{1}}}};
    const auto model = ExecutionModel{NoSlippage{}, NoCommission{},
                                     PreviousBarVolumeParticipation{.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), model);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 4u);
    expectActivity(result.tradingActivityHistory()[0], 0, 0, 1000);
    for (std::size_t bar = 1; bar < 5; ++bar)
        expectActivity(result.tradingActivityHistory()[bar], 200, 0, 1000);
    // The remaining two units after the last bar are not traded volume.
}

TEST(TradingActivityHistoryTest, CancelledPartialRemainderDoesNotCountAsTrading) {
    Script strategy{{{0,{1}}, {1,{0}}}};
    const auto model = ExecutionModel{NoSlippage{}, NoCommission{},
                                     PreviousBarVolumeParticipation{.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), model);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    expectActivity(result.tradingActivityHistory()[1], 200, 0, 1000);
    expectActivity(result.tradingActivityHistory()[2], 0, 200, 1000);
    expectActivity(result.tradingActivityHistory()[3], 0, 0, 1000);
    expectActivity(result.tradingActivityHistory()[4], 0, 0, 1000);
}

TEST(TradingActivityHistoryTest, MultipleInstrumentsAggregateBuysAndSells) {
    Script strategy{{{0,{1.5,-.5}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    expectActivity(result.tradingActivityHistory()[1], 1500, 500, 1000);
}

TEST(TradingActivityHistoryTest, ExcludesRejectedCandidatesFromAcceptedActivity) {
    auto cfg = config();
    cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    Script strategy{{{0,{.7,.6}}}};
    const auto data = market({kFlat,kFlat}, {"EQ","OTHER"});
    const auto result = BacktestEngine{cfg}.run(strategy, universe({"EQ","OTHER"}), data);
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.rejections().size(), 1u);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    expectActivity(result.tradingActivityHistory()[1], 700, 0, 1000);
    for (std::size_t bar = 2; bar < 5; ++bar)
        expectActivity(result.tradingActivityHistory()[bar], 0, 0, 1000);
}

TEST(TradingActivityHistoryTest, ContractMultiplierIsAppliedOnce) {
    Script strategy{{{0,{.5}}}};
    const auto data = market({kFlat}, {"OPT"});
    const auto result = BacktestEngine{config()}.run(strategy, universe({"OPT"}), data);
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    EXPECT_NEAR(result.fills()[0].quantity(), .05, 1e-12);
    expectActivity(result.tradingActivityHistory()[1], 500, 0, 1000);
}

TEST(TradingActivityHistoryTest, CurrentFinancingDoesNotChangeReferenceEquityOrNotional) {
    auto cfg = config();
    cfg.financing.cash_interest_rate = .365; // .1% per day
    Script strategy{{{0,{.5}}, {1,{0}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.fills().size(), 2u);
    // Bar 1 earns interest 1 before buying five units. Denominator stays 1000.
    EXPECT_NEAR(result.equityCurve()[1], 1001, 1e-9);
    expectActivity(result.tradingActivityHistory()[1], 500, 0, 1000);
    // Bar 2 earns .501 before the sale. Denominator is bar 1 close equity 1001.
    EXPECT_NEAR(result.equityCurve()[2], 1001.501, 1e-9);
    expectActivity(result.tradingActivityHistory()[2], 0, 500, 1001);
    expectActivity(result.tradingActivityHistory()[3], 0, 0, 1001.501);
}

TEST(TradingActivityHistoryTest, DividendsNeverCreateTradingActivity) {
    auto cfg = config();
    cfg.financing.dividends = {{InstrumentIndex{0}, kStart + std::chrono::days{2}, 2}};
    Script strategy{{{0,{1}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
    ASSERT_EQ(result.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(result.accountEventLog().events().size(), 1u);
    expectActivity(result.tradingActivityHistory()[2], 0, 0, 1000);
    EXPECT_NEAR(result.equityCurve()[2], 1020, 1e-9);
}

TEST(TradingActivityHistoryTest, SingleBarOrderRemainsUnexecutedWithZeroActivity) {
    Script strategy{{{0,{1}}}};
    const auto data = market({Series{{100},{100}}});
    const auto result = BacktestEngine{config()}.run(strategy, universe(), data);
    expectAligned(result, data);
    ASSERT_EQ(result.tradingActivityHistory().size(), 1u);
    EXPECT_TRUE(result.fills().empty());
    expectActivity(result.tradingActivityHistory()[0], 0, 0, 1000);
}

TEST(TradingActivityHistoryTest, RepeatedRunsDoNotAccumulateActivity) {
    const BacktestEngine engine{config()};
    Script first{{{0,{1}}}}, second;
    const auto a = engine.run(first, universe(), market());
    const auto b = engine.run(second, universe(), market());
    ASSERT_EQ(a.tradingActivityHistory().size(), 5u);
    ASSERT_EQ(b.tradingActivityHistory().size(), 5u);
    expectActivity(a.tradingActivityHistory()[1], 1000, 0, 1000);
    for (const auto& entry : b.tradingActivityHistory()) expectActivity(entry, 0, 0, 1000);
}

TEST(TradingActivityHistoryResultTest, LegacyConstructionAllowsOmittedHistory) {
    const BacktestResult empty;
    EXPECT_TRUE(empty.tradingActivityHistory().empty());
    const BacktestResult legacy{{kStart}, {1000}, ExecutionLog{}, AccountValuation{}};
    EXPECT_TRUE(legacy.tradingActivityHistory().empty());
    const BacktestResult risk_only{{kStart}, {1000}, ExecutionLog{}, AccountValuation{},
        TRADING_DAYS_PER_YEAR, {}, {}, std::vector<PortfolioRisk>(1)};
    EXPECT_EQ(risk_only.riskHistory().size(), 1u);
    EXPECT_TRUE(risk_only.tradingActivityHistory().empty());
}

TEST(TradingActivityHistoryResultTest, PreservesSuppliedSnapshots) {
    const TradingActivitySnapshot first{200, 100, 300, .3};
    const TradingActivitySnapshot second{0, 500, 500, .5};
    const BacktestResult result{{kStart,kStart+std::chrono::days{1}}, {1000,1000},
        ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {}, {}, {first,second}};
    ASSERT_EQ(result.tradingActivityHistory().size(), 2u);
    expectActivity(result.tradingActivityHistory()[0], 200, 100, 1000);
    expectActivity(result.tradingActivityHistory()[1], 0, 500, 1000);
}

TEST(TradingActivityHistoryResultTest, RejectsNonemptyHistoryWithWrongLength) {
    for (std::size_t size : {1u,3u}) {
        EXPECT_THROW((BacktestResult{{kStart,kStart+std::chrono::days{1}}, {1000,1000},
            ExecutionLog{}, AccountValuation{}, TRADING_DAYS_PER_YEAR, {}, {}, {},
            std::vector<TradingActivitySnapshot>(size)}), std::invalid_argument);
    }
    EXPECT_THROW((BacktestResult{{}, {}, ExecutionLog{}, AccountValuation{},
        TRADING_DAYS_PER_YEAR, {}, {}, {}, std::vector<TradingActivitySnapshot>(1)}),
        std::invalid_argument);
}
