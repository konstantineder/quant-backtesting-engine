// End-to-end tests of the whole engine: a deterministic strategy drives
// BacktestEngine over hand-built market data, and every figure asserted
// here was worked out on paper first.
//
// Nothing is stubbed and no component is driven directly. A failure means
// the pieces disagree about money somewhere between the signal and the
// equity curve -- order sizing, execution timing, cash settlement,
// position keeping, valuation or the metrics.
//
// The strategy is scripted rather than indicator-based on purpose. With an
// SMA the expected fills would depend on the signal logic too, and a
// broken reconciliation could hide behind a plausible-looking crossover.

#include "account/account.hpp"
#include "analytics/account_valuation.hpp"
#include "analytics/account_valuator.hpp"
#include "analytics/performance_metrics.hpp"
#include "backtesting/backtest_config.hpp"
#include "backtesting/backtest_engine.hpp"
#include "backtesting/backtest_result.hpp"
#include "common/constants.hpp"
#include "execution/fill.hpp"
#include "instrument/instrument.hpp"
#include "instrument/instrument_registry.hpp"
#include "instrument/instrument_universe.hpp"
#include "market_data/historical_market_data.hpp"
#include "strategy/strategy.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "execution/execution_model.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kEpsilon = 1e-9;
constexpr double kCash = 10'000.0;

// --------------------------------------------------------- market data --

struct Series {
    std::vector<double> open;
    std::vector<double> close;
};

// The TR-010.A price path. Open and close differ on every bar, so a fill
// taken from the wrong one is off by a visible amount rather than by
// rounding.
const Series kSeries{
    /* open  */ {98.0, 102.0, 106.0, 108.0, 109.0},
    /* close */ {100.0, 105.0, 110.0, 107.0, 112.0}
};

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

HistoricalMarketData makeMarketData(
    const std::vector<Series>& columns,
    const std::vector<std::string>& ids
) {
    const std::size_t bars = columns.front().open.size();
    const auto rows = static_cast<Eigen::Index>(bars);
    const auto cols = static_cast<Eigen::Index>(columns.size());

    OHLCVData data;
    data.open = MarketMatrix::Zero(rows, cols);
    data.close = MarketMatrix::Zero(rows, cols);
    data.high = MarketMatrix::Zero(rows, cols);
    data.low = MarketMatrix::Zero(rows, cols);
    data.volume = MarketMatrix::Constant(rows, cols, 1'000.0);

    for (Eigen::Index col = 0; col < cols; ++col) {
        const Series& series = columns[static_cast<std::size_t>(col)];
        for (Eigen::Index t = 0; t < rows; ++t) {
            const auto bar = static_cast<std::size_t>(t);
            const double open = series.open[bar];
            const double close = series.close[bar];

            data.open(t, col) = open;
            data.close(t, col) = close;
            // HistoricalMarketData requires high >= max(open, close) and
            // low <= min(open, close).
            data.high(t, col) = std::max(open, close) * 1.01;
            data.low(t, col) = std::min(open, close) * 0.99;
        }
    }

    return HistoricalMarketData{makeDates(bars), ids, data};
}

HistoricalMarketData singleInstrumentData(const Series& series = kSeries) {
    return makeMarketData({series}, {"AAPL"});
}

const InstrumentRegistry& registry() {
    static const InstrumentRegistry built = [] {
        InstrumentRegistry reg;
        reg.registerInstrument(Equity{"AAPL", "AAPL"});
        reg.registerInstrument(Equity{"MSFT", "MSFT"});
        reg.registerInstrument(EuropeanOption{
            "AAPL_CALL", "AAPL", 100.0,
            std::chrono::sys_days{std::chrono::year{2024} / 1 / 1},
            std::chrono::sys_days{std::chrono::year{2025} / 1 / 1},
            OptionType::CALL, 100.0
        });
        return reg;
    }();
    return built;
}

InstrumentUniverse makeUniverse(
    const std::vector<std::string>& ids = {"AAPL"}
) {
    return InstrumentUniverse::fromInstrumentIds(ids, registry());
}

BacktestEngine makeEngine(double cash = kCash) {
    return BacktestEngine{BacktestConfig{cash, TRADING_DAYS_PER_YEAR}};
}

// ----------------------------------------------------------- strategy --

// Emits exactly the weights it was handed, on exactly the bars it was
// handed them for, and stays silent on every other bar. Nothing is derived
// from prices, so the expected fills follow from the price path alone.
//
// A bar with no entry is a HOLD -- no emission at all, which the engine
// must distinguish from an emitted weight of zero.
class ScriptedStrategy final : public Strategy {
public:
    using Script = std::map<std::size_t, std::vector<double>>;

    explicit ScriptedStrategy(Script script) : script_(std::move(script)) {}

    bool onBar(const StrategyContext& context, TargetWeights& out) override {
        const auto entry = script_.find(context.currentIndex());
        if (entry == script_.end()) {
            return false;
        }

        out.assign(context.numInstruments(), 0.0);
        const std::size_t count =
            std::min(entry->second.size(), out.size());
        for (std::size_t slot = 0; slot < count; ++slot) {
            out[slot] = entry->second[slot];
        }
        return true;
    }

    std::unique_ptr<Strategy> clone() const override {
        return std::make_unique<ScriptedStrategy>(script_);
    }

private:
    Script script_;
};

// -------------------------------------------------------- expectations --

using RealisticExecution =
    ExecutionModel<FixedBpsSlippage, ProportionalCommission>;

RealisticExecution realisticExecution() {
    return RealisticExecution{FixedBpsSlippage{10.0}, ProportionalCommission{2.0}};
}

// Independently reconcile money from the execution trail, including multipliers.
void expectAccountingIdentities(
    const BacktestResult& result,
    const InstrumentUniverse& universe,
    const HistoricalMarketData& data
) {
    Account replay = Account::forUniverse(kCash, universe);
    double cash = kCash;
    double fees = 0.0;
    for (const Fill& fill : result.fills()) {
        const double multiplier = replay.spec(fill.instrument()).contractMultiplier();
        cash -= fill.quantity() * fill.price() * multiplier + fill.fee();
        fees += fill.fee();
        EXPECT_EQ(fill.date(), data.date(fill.barIndex()));
        const double reference = data.bar(fill.barIndex(), fill.instrument().value()).open;
        EXPECT_GE(fill.quantity() * multiplier * (fill.price() - reference) + fill.fee(),
                  -1e-9);
        replay.applyFill(fill);
    }
    const auto& final = result.finalValuation();
    EXPECT_NEAR(final.cash, cash, 1e-6);
    EXPECT_NEAR(final.total_fees, fees, 1e-9);
    EXPECT_NEAR(final.equity, final.cash + final.position_market_value, 1e-6);
    EXPECT_NEAR(final.equity - kCash,
                final.realized_pnl + final.unrealized_pnl - fees, 1e-6);
    EXPECT_NEAR(final.net_pnl, final.equity - kCash, 1e-6);
    EXPECT_NEAR(replay.realizedPnL(), final.realized_pnl, 1e-6);
}

void expectEquity(const BacktestResult& result, const std::vector<double>& expected) {
    ASSERT_EQ(result.numBars(), expected.size());
    for (std::size_t bar = 0; bar < expected.size(); ++bar) {
        EXPECT_NEAR(result.equityCurve()[bar], expected[bar], 1e-6) << "bar " << bar;
    }
}

} // namespace

// A 100-unit long opens at bar 1 and closes at bar 3. Slippage is
// carried by the execution prices; only commission contributes to fees.
TEST(BacktestTradingCostsIntegrationTest, DeterministicLongRoundTripWithTradingCosts) {
    const BacktestEngine engine = makeEngine();
    ScriptedStrategy strategy{{{0, {1.0}}, {2, {0.0}}}};

    const ExecutionModel<FixedBpsSlippage, ProportionalCommission>
    execution_model{
        FixedBpsSlippage{10.0},
        ProportionalCommission{2.0}
    };

    const BacktestResult result =
        engine.run(strategy, makeUniverse(), singleInstrumentData(), execution_model);

    // --- the two fills, and nothing else ---
    ASSERT_EQ(result.fills().size(), 2u);

    const Fill& buy = result.fills()[0];
    EXPECT_EQ(buy.barIndex(), 1u);
    EXPECT_NEAR(buy.quantity(), 100.0, kEpsilon);
    EXPECT_NEAR(buy.price(), 102.102, kEpsilon);
    EXPECT_NEAR(buy.fee(), 2.04204, kEpsilon);
    EXPECT_EQ(buy.instrument(), InstrumentIndex{0});

    const Fill& sell = result.fills()[1];
    EXPECT_EQ(sell.barIndex(), 3u);
    EXPECT_NEAR(sell.quantity(), -100.0, kEpsilon);
    EXPECT_NEAR(sell.price(), 107.892, kEpsilon);
    EXPECT_NEAR(sell.fee(), 2.15784, kEpsilon);
    EXPECT_EQ(sell.instrument(), InstrumentIndex{0});

    // --- the equity curve, bar by bar ---
    const std::vector<double> expected{
        10'000.0,
        10'287.75796,
        10'787.75796,
        10'574.80012,
        10'574.80012
    };

    ASSERT_EQ(result.numBars(), expected.size());
    for (std::size_t bar = 0; bar < expected.size(); ++bar) {
        EXPECT_NEAR(result.equityCurve()[bar], expected[bar], 1e-6)
            << "bar " << bar;
    }


    // --- the account at the end ---
    const AccountValuation& final_valuation = result.finalValuation();
    EXPECT_NEAR(final_valuation.cash, 10574.80012, 1e-6);
    EXPECT_NEAR(final_valuation.position_market_value, 0.0, 1e-6);
    EXPECT_NEAR(final_valuation.equity, 10574.80012, 1e-6);
    EXPECT_NEAR(final_valuation.realized_pnl, 579.0, 1e-6);
    EXPECT_NEAR(final_valuation.unrealized_pnl, 0.0, 1e-6);
    EXPECT_NEAR(final_valuation.total_fees, 4.19988, 1e-6);
    EXPECT_NEAR(final_valuation.net_pnl, 574.80012, 1e-6);

    // --- the metrics ---
    EXPECT_NEAR(result.metrics().total_return, 0.057480012, 1e-9);
    // Peak at bar 2; exit costs are reflected in bar 3's trough.
    EXPECT_NEAR(result.metrics().max_drawdown, (10'787.75796 - 10'574.80012) / 10'787.75796, 1e-9);
    EXPECT_EQ(result.metrics().num_bars, 5u);
    expectAccountingIdentities(result, makeUniverse(), singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, TradingCostDecomposition) {
    const auto run = [](const auto& model) {
        ScriptedStrategy strategy{{{0, {1.0}}, {2, {0.0}}}};
        auto result = makeEngine().run(strategy, makeUniverse(), singleInstrumentData(), model);
        expectAccountingIdentities(result, makeUniverse(), singleInstrumentData());
        return result;
    };
    const auto frictionless = run(ExecutionModel<>{});
    const auto slippage = run(ExecutionModel{FixedBpsSlippage{10.0}, NoCommission{}});
    const auto commission = run(ExecutionModel{NoSlippage{}, ProportionalCommission{2.0}});
    const auto realistic = run(realisticExecution());
    EXPECT_NEAR(frictionless.finalValuation().equity, 10'600.0, 1e-6);
    EXPECT_NEAR(slippage.finalValuation().equity, 10'579.0, 1e-6);
    EXPECT_NEAR(commission.finalValuation().equity, 10'595.8, 1e-6);
    EXPECT_NEAR(realistic.finalValuation().equity, 10'574.80012, 1e-6);
    EXPECT_NEAR(frictionless.finalValuation().equity - slippage.finalValuation().equity,
                21.0, 1e-6);
    EXPECT_NEAR(realistic.finalValuation().total_fees, 4.19988, 1e-9);
    EXPECT_NEAR(frictionless.finalValuation().equity - realistic.finalValuation().equity,
                25.19988, 1e-6);
}

TEST(BacktestTradingCostsIntegrationTest, DeterministicShortRoundTripWithTradingCosts) {
    ScriptedStrategy strategy{{{0, {-1.0}}, {2, {0.0}}}};
    const auto result = makeEngine().run(
        strategy, makeUniverse(), singleInstrumentData(), realisticExecution());
    ASSERT_EQ(result.fills().size(), 2u);
    const auto& sell = result.fills()[0];
    const auto& buy = result.fills()[1];
    EXPECT_EQ(sell.barIndex(), 1u);
    EXPECT_NEAR(sell.quantity(), -100.0, kEpsilon);
    EXPECT_NEAR(sell.price(), 101.898, kEpsilon);
    EXPECT_NEAR(sell.fee(), 2.03796, kEpsilon);
    EXPECT_EQ(buy.barIndex(), 3u);
    EXPECT_NEAR(buy.quantity(), 100.0, kEpsilon);
    EXPECT_NEAR(buy.price(), 108.108, kEpsilon);
    EXPECT_NEAR(buy.fee(), 2.16216, kEpsilon);
    expectEquity(result, {10'000.0, 9'687.76204, 9'187.76204, 9'374.79988, 9'374.79988});
    const auto& final = result.finalValuation();
    EXPECT_NEAR(final.cash, 9'374.79988, 1e-6);
    EXPECT_NEAR(final.equity, 9'374.79988, 1e-6);
    EXPECT_NEAR(final.position_market_value, 0.0, 1e-6);
    EXPECT_NEAR(final.realized_pnl, -621.0, 1e-6);
    EXPECT_NEAR(final.unrealized_pnl, 0.0, 1e-6);
    EXPECT_NEAR(final.total_fees, 4.20012, kEpsilon);
    EXPECT_NEAR(final.net_pnl, -625.20012, 1e-6);
    EXPECT_NEAR(result.metrics().total_return, -0.062520012, kEpsilon);
    expectAccountingIdentities(result, makeUniverse(), singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, OpenPositionWithTradingCosts) {
    ScriptedStrategy strategy{{{0, {1.0}}}};
    const auto universe = makeUniverse();
    const auto result = makeEngine().run(
        strategy, universe, singleInstrumentData(), realisticExecution());
    ASSERT_EQ(result.fills().size(), 1u); // HOLD must not liquidate at the end.
    const auto& fill = result.fills().front();
    EXPECT_EQ(fill.barIndex(), 1u);
    EXPECT_NEAR(fill.quantity(), 100.0, kEpsilon);
    EXPECT_NEAR(fill.price(), 102.102, kEpsilon);
    Account replay = Account::forUniverse(kCash, universe);
    replay.applyFill(fill);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).quantity(), 100.0, kEpsilon);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).averagePrice(), 102.102, kEpsilon);
    const auto& final = result.finalValuation();
    EXPECT_NEAR(final.cash, -212.24204, 1e-6);
    EXPECT_NEAR(final.position_market_value, 11'200.0, 1e-6);
    EXPECT_NEAR(final.realized_pnl, 0.0, 1e-6);
    EXPECT_NEAR(final.unrealized_pnl, 989.8, 1e-6);
    EXPECT_NEAR(final.total_fees, 2.04204, kEpsilon);
    EXPECT_NEAR(final.net_pnl, 987.75796, 1e-6);
    EXPECT_NEAR(final.equity, 10'987.75796, 1e-6);
    expectAccountingIdentities(result, universe, singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, TradingCostsAffectSubsequentOrderSizing) {
    ScriptedStrategy strategy{{{0, {1.0}}, {2, {-1.0}}}};
    const auto universe = makeUniverse();
    const auto result = makeEngine().run(
        strategy, universe, singleInstrumentData(), realisticExecution());
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_NEAR(result.fills()[0].quantity(), 100.0, kEpsilon);
    EXPECT_NEAR(result.fills()[0].price(), 102.102, kEpsilon);
    EXPECT_NEAR(result.fills()[0].fee(), 2.04204, kEpsilon);
    EXPECT_NEAR(result.equityCurve()[2], 10'787.75796, 1e-6);
    const double target = -10'787.75796 / 110.0;
    const double quantity = target - 100.0;
    const double fee = std::abs(quantity) * 107.892 * 0.0002;
    const auto& reversal = result.fills()[1];
    EXPECT_EQ(reversal.barIndex(), 3u);
    EXPECT_NEAR(reversal.quantity(), quantity, kEpsilon);
    EXPECT_NEAR(reversal.price(), 107.892, kEpsilon);
    EXPECT_NEAR(reversal.fee(), fee, kEpsilon);
    Account replay = Account::forUniverse(kCash, universe);
    for (const auto& fill : result.fills()) replay.applyFill(fill);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).quantity(), target, kEpsilon);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).averagePrice(), 107.892, kEpsilon);
    const double unrealized = target * (112.0 - 107.892);
    EXPECT_NEAR(result.finalValuation().realized_pnl, 579.0, 1e-6);
    EXPECT_NEAR(result.finalValuation().unrealized_pnl, unrealized, 1e-6);
    EXPECT_NEAR(result.finalValuation().total_fees, 2.04204 + fee, kEpsilon);
    EXPECT_NEAR(result.finalValuation().equity,
                kCash + 579.0 + unrealized - 2.04204 - fee, 1e-6);
    expectAccountingIdentities(result, universe, singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, NoTradesProduceNoTradingCosts) {
    ScriptedStrategy strategy{ScriptedStrategy::Script{}};
    const auto result = makeEngine().run(
        strategy, makeUniverse(), singleInstrumentData(), realisticExecution());
    EXPECT_TRUE(result.fills().empty());
    expectEquity(result, std::vector<double>(5, kCash));
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 0.0);
    EXPECT_DOUBLE_EQ(result.finalValuation().net_pnl, 0.0);
    EXPECT_DOUBLE_EQ(result.metrics().total_return, 0.0);
    EXPECT_DOUBLE_EQ(result.metrics().volatility, 0.0);
    EXPECT_DOUBLE_EQ(result.metrics().sharpe_ratio, 0.0);
    expectAccountingIdentities(result, makeUniverse(), singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, TradingCostsRespectContractMultiplier) {
    const auto universe = makeUniverse({"AAPL_CALL"});
    const auto data = makeMarketData({kSeries}, {"AAPL_CALL"});
    // Multiplier 100: 50% equity at close 100 means 0.5 contracts.
    ScriptedStrategy strategy{{{0, {0.5}}, {2, {0.0}}}};
    const auto result = makeEngine().run(strategy, universe, data, realisticExecution());
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_NEAR(result.fills()[0].quantity(), 0.5, kEpsilon);
    EXPECT_NEAR(result.fills()[1].quantity(), -0.5, kEpsilon);
    EXPECT_NEAR(result.fills()[0].price(), 102.102, kEpsilon);
    EXPECT_NEAR(result.fills()[1].price(), 107.892, kEpsilon);
    EXPECT_NEAR(result.fills()[0].fee(), 1.02102, kEpsilon);
    EXPECT_NEAR(result.fills()[1].fee(), 1.07892, kEpsilon);
    expectEquity(result, {10'000.0, 10'143.87898, 10'393.87898,
                         10'287.40006, 10'287.40006});
    EXPECT_NEAR(result.finalValuation().cash, 10'287.40006, 1e-6);
    EXPECT_NEAR(result.finalValuation().realized_pnl, 289.5, 1e-6);
    EXPECT_NEAR(result.finalValuation().total_fees, 2.09994, kEpsilon);
    expectAccountingIdentities(result, universe, data);
}

TEST(BacktestTradingCostsIntegrationTest, MultipleInstrumentsAccumulateFees) {
    const Series other{{48.0, 52.0, 56.0, 58.0, 59.0},
                       {50.0, 55.0, 60.0, 57.0, 62.0}};
    const auto universe = makeUniverse({"AAPL", "MSFT"});
    const auto data = makeMarketData({kSeries, other}, {"AAPL", "MSFT"});
    ScriptedStrategy strategy{{{0, {0.5, 0.5}}, {2, {0.0, 0.0}}}};
    const auto result = makeEngine().run(strategy, universe, data, realisticExecution());
    ASSERT_EQ(result.fills().size(), 4u);
    const std::vector<double> quantities{50.0, 100.0, -50.0, -100.0};
    const std::vector<double> prices{102.102, 52.052, 107.892, 57.942};
    const std::vector<double> fees{1.02102, 1.04104, 1.07892, 1.15884};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& fill = result.fills()[i];
        EXPECT_EQ(fill.instrument(), InstrumentIndex{i % 2});
        EXPECT_EQ(fill.barIndex(), i < 2 ? 1u : 3u);
        EXPECT_NEAR(fill.quantity(), quantities[i], kEpsilon);
        EXPECT_NEAR(fill.price(), prices[i], kEpsilon);
        EXPECT_NEAR(fill.fee(), fees[i], kEpsilon);
    }
    expectEquity(result, {10'000.0, 10'437.63794, 11'187.63794,
                         10'874.20018, 10'874.20018});
    EXPECT_NEAR(result.finalValuation().cash, 10'874.20018, 1e-6);
    EXPECT_NEAR(result.finalValuation().realized_pnl, 878.5, 1e-6);
    EXPECT_NEAR(result.finalValuation().total_fees, 4.29982, kEpsilon);
    expectAccountingIdentities(result, universe, data);
}

TEST(BacktestTradingCostsIntegrationTest, ExecutionLogReproducesAccountWithFees) {
    ScriptedStrategy strategy{{{0, {1.0}}, {2, {-1.0}}}};
    const auto universe = makeUniverse();
    const auto data = singleInstrumentData();
    const auto result = makeEngine().run(strategy, universe, data, realisticExecution());
    ASSERT_EQ(result.executionLog().fills().size(), 2u);
    Account replay = Account::forUniverse(kCash, universe);
    for (const auto& fill : result.executionLog().fills()) replay.applyFill(fill);
    const std::vector<double> closes{112.0};
    const auto actual = AccountValuator{}.evaluateWithPrices(replay, closes);
    const auto& expected = result.finalValuation();
    EXPECT_NEAR(actual.cash, expected.cash, 1e-6);
    EXPECT_NEAR(actual.position_market_value, expected.position_market_value, 1e-6);
    EXPECT_NEAR(actual.equity, expected.equity, 1e-6);
    EXPECT_NEAR(actual.realized_pnl, expected.realized_pnl, 1e-6);
    EXPECT_NEAR(actual.unrealized_pnl, expected.unrealized_pnl, 1e-6);
    EXPECT_NEAR(actual.total_fees, expected.total_fees, kEpsilon);
    EXPECT_NEAR(actual.net_pnl, expected.net_pnl, 1e-6);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).quantity(), -10'787.75796 / 110.0, kEpsilon);
    EXPECT_NEAR(replay.position(InstrumentIndex{0}).averagePrice(), 107.892, kEpsilon);
    expectAccountingIdentities(result, universe, data);
}

TEST(BacktestTradingCostsIntegrationTest, RepeatedRunsDoNotAccumulateFees) {
    const auto engine = makeEngine();
    const auto model = realisticExecution();
    ScriptedStrategy first{{{0, {1.0}}, {2, {0.0}}}};
    ScriptedStrategy second = first;
    const auto a = engine.run(first, makeUniverse(), singleInstrumentData(), model);
    const auto b = engine.run(second, makeUniverse(), singleInstrumentData(), model);
    ASSERT_EQ(a.numBars(), b.numBars());
    ASSERT_EQ(a.fills().size(), 2u);
    ASSERT_EQ(b.fills().size(), 2u);
    for (std::size_t bar = 0; bar < a.numBars(); ++bar)
        EXPECT_DOUBLE_EQ(a.equityCurve()[bar], b.equityCurve()[bar]);
    for (std::size_t i = 0; i < a.fills().size(); ++i) {
        EXPECT_EQ(a.fills()[i].orderId(), b.fills()[i].orderId());
        EXPECT_DOUBLE_EQ(a.fills()[i].quantity(), b.fills()[i].quantity());
        EXPECT_DOUBLE_EQ(a.fills()[i].price(), b.fills()[i].price());
        EXPECT_DOUBLE_EQ(a.fills()[i].fee(), b.fills()[i].fee());
    }
    EXPECT_NEAR(a.finalValuation().total_fees, 4.19988, kEpsilon);
    EXPECT_NEAR(b.finalValuation().total_fees, 4.19988, kEpsilon);
    EXPECT_DOUBLE_EQ(a.finalValuation().cash, b.finalValuation().cash);
    expectAccountingIdentities(a, makeUniverse(), singleInstrumentData());
    expectAccountingIdentities(b, makeUniverse(), singleInstrumentData());
}

TEST(BacktestTradingCostsIntegrationTest, PerformanceMetricsMatchCostAdjustedEquity) {
    ScriptedStrategy strategy{{{0, {1.0}}, {2, {0.0}}}};
    const auto result = makeEngine().run(
        strategy, makeUniverse(), singleInstrumentData(), realisticExecution());
    const std::vector<double> expected{10'000.0, 10'287.75796, 10'787.75796,
                                       10'574.80012, 10'574.80012};
    // Two-pass sample variance, independent of production's Welford calculation.
    std::vector<double> returns;
    double mean = 0.0;
    for (std::size_t i = 1; i < expected.size(); ++i) {
        returns.push_back(expected[i] / expected[i - 1] - 1.0);
        mean += returns.back();
    }
    mean /= static_cast<double>(returns.size());
    double squared_deviations = 0.0;
    for (double r : returns) squared_deviations += (r - mean) * (r - mean);
    const double stdev = std::sqrt(squared_deviations / (returns.size() - 1));
    EXPECT_EQ(result.metrics().num_bars, 5u);
    EXPECT_NEAR(result.metrics().total_return, 0.057480012, kEpsilon);
    EXPECT_NEAR(result.metrics().max_drawdown,
                (10'787.75796 - 10'574.80012) / 10'787.75796, kEpsilon);
    EXPECT_NEAR(result.metrics().volatility, stdev * std::sqrt(TRADING_DAYS_PER_YEAR), kEpsilon);
    EXPECT_NEAR(result.metrics().sharpe_ratio,
                mean / stdev * std::sqrt(TRADING_DAYS_PER_YEAR), kEpsilon);
}
