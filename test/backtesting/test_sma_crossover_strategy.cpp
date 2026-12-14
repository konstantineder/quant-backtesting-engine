#include "strategy/sma_crossover_strategy.hpp"

#include "backtesting/backtest_config.hpp"
#include "backtesting/backtest_engine.hpp"
#include "backtesting/backtest_result.hpp"
#include "common/constants.hpp"
#include "execution/fill.hpp"
#include "instrument/instrument.hpp"
#include "instrument/instrument_registry.hpp"
#include "instrument/instrument_universe.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::size_t kShortWindow = 2;
constexpr std::size_t kLongWindow = 4;

// First bar at which the long SMA is defined.
constexpr std::size_t kFirstValidIndex = kLongWindow - 1;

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

// Two instruments; `closes_a` and `closes_b` must have equal length.
HistoricalMarketData makeMarketData(
    const std::vector<double>& closes_a,
    const std::vector<double>& closes_b
) {
    const Eigen::Index rows =
        static_cast<Eigen::Index>(closes_a.size());
    const Eigen::Index cols = 2;

    OHLCVData data;
    data.open = MarketMatrix::Constant(rows, cols, 100.0);
    data.high = MarketMatrix::Constant(rows, cols, 110.0);
    data.low = MarketMatrix::Constant(rows, cols, 90.0);
    data.close = MarketMatrix::Zero(rows, cols);
    data.volume = MarketMatrix::Constant(rows, cols, 1000.0);

    for (Eigen::Index t = 0; t < rows; ++t) {
        data.close(t, 0) = closes_a[static_cast<std::size_t>(t)];
        data.close(t, 1) = closes_b[static_cast<std::size_t>(t)];
    }

    return HistoricalMarketData(
        makeDates(closes_a.size()),
        {"AAPL", "MSFT"},
        data
    );
}

HistoricalMarketData makeDataFor(const std::vector<double>& closes) {
    return makeMarketData(
        closes,
        std::vector<double>(closes.size(), 100.0)
    );
}

// Rising prices: short SMA above long SMA from the first valid bar on.
HistoricalMarketData makeRisingData() {
    return makeDataFor({100.0, 101.0, 102.0, 103.0, 104.0});
}

// Falling prices: short SMA below long SMA from the first valid bar on.
HistoricalMarketData makeFallingData() {
    return makeDataFor({104.0, 103.0, 102.0, 101.0, 100.0});
}

// Rises, then falls, then rises sharply. With windows 2/4 the position
// switches at index 3 (long), 6 (cash) and 11 (long again).
HistoricalMarketData makeSwitchingData() {
    return makeDataFor({
        100.0, 101.0, 102.0, 103.0, 104.0, 103.0,
        101.0, 98.0, 94.0, 90.0, 100.0, 110.0
    });
}

SmaCrossoverStrategy makeStrategy(std::size_t instrument_index = 0) {
    return SmaCrossoverStrategy(
        instrument_index,
        kShortWindow,
        kLongWindow
    );
}

// --- driving the strategy through the engine ---------------------------

constexpr double kEngineCash = 10'000.0;

const InstrumentRegistry& registry() {
    static const InstrumentRegistry built = [] {
        InstrumentRegistry reg;
        reg.registerInstrument(Equity{"AAPL", "AAPL"});
        reg.registerInstrument(Equity{"MSFT", "MSFT"});
        return reg;
    }();
    return built;
}

InstrumentUniverse makeUniverse() {
    return InstrumentUniverse::fromInstrumentIds(
        std::vector<std::string>{"AAPL", "MSFT"}, registry()
    );
}

BacktestEngine makeEngine() {
    return BacktestEngine{
        BacktestConfig{kEngineCash, TRADING_DAYS_PER_YEAR}
    };
}

void expectWeights(const StrategyDecision& decision, const std::vector<double>& expected) {
    ASSERT_TRUE(decision.has_value());
    ASSERT_TRUE(std::holds_alternative<TargetWeights>(*decision));
    const auto& weights = std::get<TargetWeights>(*decision);
    ASSERT_EQ(weights.size(), expected.size());
    for (std::size_t slot = 0; slot < expected.size(); ++slot)
        EXPECT_DOUBLE_EQ(weights[slot], expected[slot]);
}

} // namespace

TEST(SmaCrossoverStrategyTest, RejectsInvalidWindows) {
    EXPECT_THROW(SmaCrossoverStrategy(0, 0, 4), std::invalid_argument);
    EXPECT_THROW(SmaCrossoverStrategy(0, 2, 0), std::invalid_argument);
    EXPECT_THROW(SmaCrossoverStrategy(0, 4, 4), std::invalid_argument);
    EXPECT_THROW(SmaCrossoverStrategy(0, 5, 4), std::invalid_argument);
    EXPECT_NO_THROW(SmaCrossoverStrategy(0, 2, 4));
}

TEST(SmaCrossoverStrategyTest, Warmup_NoSignal) {
    const auto data = makeRisingData();
    auto strategy = makeStrategy();
    for (std::size_t bar = 0; bar < kFirstValidIndex; ++bar)
        EXPECT_FALSE(strategy.onBar(StrategyContext{data, bar}).has_value());
}

TEST(SmaCrossoverStrategyTest, FirstValidBar_EmitsLongSignal) {
    const auto data = makeRisingData();
    auto strategy = makeStrategy();
    expectWeights(strategy.onBar(StrategyContext{data, kFirstValidIndex}), {1, 0});
}

// The first valid bar emits even when the position is cash, so the engine
// learns the intended target weights instead of guessing them.
TEST(SmaCrossoverStrategyTest, FirstValidBar_EmitsCashSignal) {
    const auto data = makeFallingData();
    auto strategy = makeStrategy();
    expectWeights(strategy.onBar(StrategyContext{data, kFirstValidIndex}), {0, 0});
}

TEST(SmaCrossoverStrategyTest, UnchangedSignal_NoEmission) {
    const auto data = makeRisingData();
    auto strategy = makeStrategy();
    expectWeights(strategy.onBar(StrategyContext{data, kFirstValidIndex}), {1, 0});
    for (std::size_t bar = kFirstValidIndex + 1; bar < data.numDates(); ++bar)
        EXPECT_FALSE(strategy.onBar(StrategyContext{data, bar}).has_value());
}

TEST(SmaCrossoverStrategyTest, EmitsOnEveryPositionSwitch) {
    const auto data = makeSwitchingData();
    auto strategy = makeStrategy();
    const std::vector<std::pair<std::size_t, double>> expected{{3,1}, {6,0}, {11,1}};
    std::vector<std::pair<std::size_t, double>> emitted;
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        if (auto decision = strategy.onBar(StrategyContext{data, bar})) {
            ASSERT_TRUE(std::holds_alternative<TargetWeights>(*decision));
            const auto& weights = std::get<TargetWeights>(*decision);
            ASSERT_EQ(weights.size(), 2u);
            emitted.emplace_back(bar, weights[0]);
        }
    }
    EXPECT_EQ(emitted, expected);
}

TEST(SmaCrossoverStrategyTest, TradesTheSelectedInstrumentOnly) {
    const auto data = makeMarketData({100,100,100,100,100}, {100,101,102,103,104});
    auto strategy = makeStrategy(1);
    expectWeights(strategy.onBar(StrategyContext{data, kFirstValidIndex}), {0, 1});
}

TEST(SmaCrossoverStrategyTest, EmitsCompleteUniverseTarget) {
    const auto data = makeFallingData();
    auto strategy = makeStrategy();
    expectWeights(strategy.onBar(StrategyContext{data, kFirstValidIndex}), {0, 0});
}

TEST(SmaCrossoverStrategyTest, RejectsOutOfRangeInstrument) {
    const auto data = makeRisingData();
    auto strategy = makeStrategy(7);
    EXPECT_THROW((void)strategy.onBar(StrategyContext{data, kFirstValidIndex}), std::out_of_range);
}

TEST(SmaCrossoverStrategyTest, FreshInstanceCopiesConfiguration) {
    SmaCrossoverStrategy strategy(1, 3, 7);

    const auto copy = strategy.freshInstance();
    EXPECT_EQ(copy.instrumentIndex(), 1u);
    EXPECT_EQ(copy.shortWindow(), 3u);
    EXPECT_EQ(copy.longWindow(), 7u);
}

TEST(SmaCrossoverStrategyTest, FreshInstanceResetsSignalState) {
    const auto data = makeRisingData();
    auto original = makeStrategy();
    for (std::size_t bar = 0; bar < data.numDates(); ++bar)
        (void)original.onBar(StrategyContext{data, bar});
    const StrategyContext last{data, 4};
    EXPECT_FALSE(original.onBar(last).has_value());
    auto fresh = original.freshInstance();
    expectWeights(fresh.onBar(last), {1, 0});
}

TEST(SmaCrossoverStrategyTest, ValueCopyPreservesStateWhileFreshInstanceLeavesOriginalUntouched) {
    const auto data = makeRisingData();
    auto original = makeStrategy();
    const StrategyContext context{data, kFirstValidIndex};
    expectWeights(original.onBar(context), {1, 0});
    auto copy = original;
    auto fresh = original.freshInstance();
    EXPECT_FALSE(copy.onBar(context).has_value());
    EXPECT_FALSE(original.onBar(context).has_value());
    expectWeights(fresh.onBar(context), {1, 0});
    EXPECT_FALSE(original.onBar(context).has_value());
}

// ----------------------------------------- the strategy under the engine --
//
// The tests above pin down what the strategy EMITS. These pin down what
// the engine then DOES with it, which is a different claim: an emission on
// bar b must turn into exactly one trade on bar b + 1, and no trade at all
// on the bars in between.
//
// makeSwitchingData opens every bar at 100, so these runs say nothing
// about execution pricing -- that is what the integration suite's varying
// opens are for. Here a flat open isolates the timing.

TEST(SmaCrossoverStrategyTest, EngineRun_TradesOneBarAfterEachSignal) {
    const BacktestEngine engine = makeEngine();
    HistoricalMarketData market_data = makeSwitchingData();
    SmaCrossoverStrategy strategy = makeStrategy();

    const BacktestResult result =
        engine.run(strategy, makeUniverse(), market_data);

    // Signals land on bars 3 (long), 6 (cash) and 11 (long again). The
    // last one has no bar left to execute on, so only two trades happen.
    ASSERT_EQ(result.fills().size(), 2u);

    EXPECT_EQ(result.fills()[0].barIndex(), 4u);
    EXPECT_EQ(result.fills()[0].side(), OrderSide::BUY);
    EXPECT_EQ(result.fills()[0].instrument(), InstrumentIndex{0});

    EXPECT_EQ(result.fills()[1].barIndex(), 7u);
    EXPECT_EQ(result.fills()[1].side(), OrderSide::SELL);
    EXPECT_EQ(result.fills()[1].instrument(), InstrumentIndex{0});

    // The cash signal on bar 6 closes the position exactly.
    EXPECT_NEAR(
        result.fills()[1].quantity(), -result.fills()[0].quantity(), 1e-9
    );
    EXPECT_NEAR(result.finalValuation().position_market_value, 0.0, 1e-6);
}

// Warmup emits nothing, so the account must still be untouched cash on
// every bar before the first signal can be executed.
TEST(SmaCrossoverStrategyTest, EngineRun_WarmupDoesNotTrade) {
    const BacktestEngine engine = makeEngine();
    HistoricalMarketData market_data = makeSwitchingData();
    SmaCrossoverStrategy strategy = makeStrategy();

    const BacktestResult result =
        engine.run(strategy, makeUniverse(), market_data);

    // First signal on bar 3, first possible execution on bar 4.
    for (std::size_t bar = 0; bar <= kFirstValidIndex; ++bar) {
        EXPECT_NEAR(result.equityCurve()[bar], kEngineCash, 1e-9)
            << "bar " << bar;
    }

    for (const Fill& fill : result.fills()) {
        EXPECT_GT(fill.barIndex(), kFirstValidIndex);
    }
}

// A run only trades the instrument the strategy was configured for, even
// though the universe holds two.
TEST(SmaCrossoverStrategyTest, EngineRun_TradesTheSelectedInstrumentOnly) {
    const BacktestEngine engine = makeEngine();
    HistoricalMarketData market_data = makeMarketData(
        std::vector<double>(12, 100.0),
        {100.0, 101.0, 102.0, 103.0, 104.0, 103.0,
         101.0, 98.0, 94.0, 90.0, 100.0, 110.0}
    );
    SmaCrossoverStrategy strategy = makeStrategy(1);

    const BacktestResult result =
        engine.run(strategy, makeUniverse(), market_data);

    ASSERT_FALSE(result.fills().empty());
    for (const Fill& fill : result.fills()) {
        EXPECT_EQ(fill.instrument(), InstrumentIndex{1});
    }
}

// A fresh instance carries configuration but no signal state, so running it
// from scratch reproduces the original run exactly.
TEST(SmaCrossoverStrategyTest, EngineRunFreshInstanceReproducesTheRun) {
    const BacktestEngine engine = makeEngine();
    HistoricalMarketData market_data = makeSwitchingData();

    SmaCrossoverStrategy original = makeStrategy();
    const BacktestResult reference =
        engine.run(original, makeUniverse(), market_data);

    auto worker = original.freshInstance();
    const BacktestResult repeated =
        engine.run(worker, makeUniverse(), market_data);

    ASSERT_EQ(reference.numBars(), repeated.numBars());
    for (std::size_t bar = 0; bar < reference.numBars(); ++bar) {
        EXPECT_DOUBLE_EQ(
            reference.equityCurve()[bar], repeated.equityCurve()[bar]
        ) << "bar " << bar;
    }

    ASSERT_EQ(reference.fills().size(), repeated.fills().size());
    for (std::size_t i = 0; i < reference.fills().size(); ++i) {
        EXPECT_EQ(reference.fills()[i].barIndex(), repeated.fills()[i].barIndex());
        EXPECT_DOUBLE_EQ(
            reference.fills()[i].quantity(), repeated.fills()[i].quantity()
        );
    }
}

TEST(SmaCrossoverStrategyTest, EarlierDecisionRetainsItsTargetAfterLaterEmissions) {
    const auto data = makeSwitchingData();
    auto strategy = makeStrategy();
    const auto first = strategy.onBar(StrategyContext{data, 3});
    const auto second = strategy.onBar(StrategyContext{data, 6});
    expectWeights(first, {1, 0});
    expectWeights(second, {0, 0});
}

TEST(StatefulSmaCrossoverStrategyTest, MatchesStatelessFromFirstWarmupBarThroughSwitches) {
    const auto data = makeSwitchingData();
    StatefulSmaCrossoverStrategy streaming(0, kShortWindow, kLongWindow);
    StatelessSmaCrossoverStrategy batch(0, kShortWindow, kLongWindow);
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        const auto expected = batch.onBar(StrategyContext{data, bar});
        const auto actual = streaming.onBar(StrategyContext{data, bar});
        ASSERT_EQ(actual.has_value(), expected.has_value()) << bar;
        if (expected) {
            const auto& wanted = std::get<TargetWeights>(*expected);
            const auto& got = std::get<TargetWeights>(*actual);
            ASSERT_EQ(got.size(), wanted.size());
            for (std::size_t slot = 0; slot < wanted.size(); ++slot) EXPECT_EQ(got[slot], wanted[slot]);
        }
    }
    auto fresh = streaming.freshInstance();
    EXPECT_FALSE(fresh.onBar(StrategyContext{data, 0}));
    EXPECT_THROW((void)streaming.onBar(StrategyContext{data, 0}), std::invalid_argument);
}

TEST(StatefulSmaCrossoverStrategyTest, RejectsSkippedAndRepeatedBarsWithoutAdvancing) {
    const auto data = makeRisingData();
    StatefulSmaCrossoverStrategy streaming(0, 1, 2);
    EXPECT_THROW((void)streaming.onBar(StrategyContext{data, 1}), std::invalid_argument);
    EXPECT_FALSE(streaming.onBar(StrategyContext{data, 0}));
    EXPECT_THROW((void)streaming.onBar(StrategyContext{data, 0}), std::invalid_argument);
    EXPECT_THROW((void)streaming.onBar(StrategyContext{data, 2}), std::invalid_argument);
    expectWeights(streaming.onBar(StrategyContext{data, 1}), {1, 0});
}

TEST(StrategyContextHistoryTest, IncludesCurrentBarAndReturnsChronologicalPrices) {
    const auto data = makeRisingData();
    const StrategyContext first(data, 0), last(data, 4);
    EXPECT_EQ(first.closePrices(0, 1), (std::vector<double>{100}));
    EXPECT_EQ(last.closePrices(0, 3), (std::vector<double>{102, 103, 104}));
    EXPECT_THROW((void)first.closePrices(0, 2), std::out_of_range);
    EXPECT_THROW((void)first.closePrices(0, 0), std::invalid_argument);
    EXPECT_THROW((void)last.closePrices(2, 1), std::out_of_range);
}
