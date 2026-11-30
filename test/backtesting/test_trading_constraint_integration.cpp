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

BacktestEngine constrainedEngine() {
    return BacktestEngine{BacktestConfig{
        kCash, TRADING_DAYS_PER_YEAR, TradingConstraintMode::CASH_ONLY}};
}
const Series kFlat{{100, 100, 100, 100, 100}, {100, 100, 100, 100, 100}};

void expectRejection(const BacktestResult& result, std::size_t offset,
                     unsigned long long id, std::size_t slot, std::size_t bar,
                     OrderRejectionReason reason = OrderRejectionReason::INSUFFICIENT_CASH) {
    ASSERT_LT(offset, result.rejections().size());
    const auto& rejection = result.rejections()[offset];
    EXPECT_EQ(rejection.order_id, OrderId{id});
    EXPECT_EQ(rejection.instrument, InstrumentIndex{slot});
    EXPECT_EQ(rejection.bar_index, bar);
    EXPECT_EQ(rejection.date, makeDates(5)[bar]);
    EXPECT_EQ(rejection.reason, reason);
}
} // namespace

TEST(TradingConstraintIntegrationTest, RejectsGapAtNextOpenAndDoesNotRetryOnHold) {
    ScriptedStrategy strategy{{{0, {1.0}}}};
    const auto result = constrainedEngine().run(strategy, makeUniverse(), singleInstrumentData());
    EXPECT_TRUE(result.fills().empty());
    ASSERT_EQ(result.rejections().size(), 1u);
    expectRejection(result, 0, 1, 0, 1);
    for (double equity : result.equityCurve()) EXPECT_DOUBLE_EQ(equity, kCash);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, kCash);
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 0);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 0);
    EXPECT_DOUBLE_EQ(result.finalValuation().net_pnl, 0);
    // Legacy default remains unrestricted.
    ScriptedStrategy unrestricted{{{0, {1.0}}}};
    const auto legacy = makeEngine().run(unrestricted, makeUniverse(), singleInstrumentData());
    ASSERT_EQ(legacy.fills().size(), 1u);
    EXPECT_TRUE(legacy.rejections().empty());
    EXPECT_DOUBLE_EQ(legacy.finalValuation().cash, -200);
}
TEST(TradingConstraintIntegrationTest, IncludesSlippageAndCommissionAtExecution) {
    const auto run = [](const auto& model) {
        ScriptedStrategy strategy{{{0, {1.0}}}};
        return constrainedEngine().run(strategy, makeUniverse(), singleInstrumentData(kFlat), model);
    };
    const auto accepted = run(ExecutionModel<>{});
    ASSERT_EQ(accepted.fills().size(), 1u);
    EXPECT_TRUE(accepted.rejections().empty());
    EXPECT_DOUBLE_EQ(accepted.finalValuation().cash, 0);
    const auto slippage = run(ExecutionModel{FixedBpsSlippage{10}, NoCommission{}});
    const auto commission = run(ExecutionModel{NoSlippage{}, ProportionalCommission{2}});
    for (const auto* result : {&slippage, &commission}) {
        EXPECT_TRUE(result->fills().empty());
        ASSERT_EQ(result->rejections().size(), 1u);
        expectRejection(*result, 0, 1, 0, 1);
        EXPECT_DOUBLE_EQ(result->finalValuation().cash, kCash);
        EXPECT_DOUBLE_EQ(result->finalValuation().total_fees, 0);
    }
}
TEST(TradingConstraintIntegrationTest, SequentialBuysUseUpdatedAccount) {
    const auto data = makeMarketData({kFlat, kFlat}, {"AAPL", "MSFT"});
    const auto universe = makeUniverse({"AAPL", "MSFT"});
    for (bool reverse : {false, true}) {
        ScriptedStrategy strategy{{{0, reverse ? std::vector<double>{0.6, 0.7}
                                              : std::vector<double>{0.7, 0.6}}}};
        const auto result = constrainedEngine().run(strategy, universe, data);
        ASSERT_EQ(result.fills().size(), 1u);
        ASSERT_EQ(result.rejections().size(), 1u);
        const auto& fill = result.fills()[0];
        EXPECT_EQ(fill.orderId(), OrderId{1});
        EXPECT_EQ(fill.instrument(), InstrumentIndex{0});
        EXPECT_EQ(fill.barIndex(), 1u);
        EXPECT_EQ(fill.date(), data.date(1));
        EXPECT_DOUBLE_EQ(fill.quantity(), reverse ? 60 : 70);
        expectRejection(result, 0, 2, 1, 1);
        EXPECT_DOUBLE_EQ(result.finalValuation().cash, reverse ? 4000 : 3000);
        EXPECT_DOUBLE_EQ(result.finalValuation().equity, kCash);
    }
}
TEST(TradingConstraintIntegrationTest, SaleFundsLaterBuyButDoesNotRetryEarlierBuy) {
    const auto data = makeMarketData({kFlat, kFlat}, {"AAPL", "MSFT"});
    const auto universe = makeUniverse({"AAPL", "MSFT"});
    for (bool sell_first : {true, false}) {
        ScriptedStrategy strategy{sell_first
            ? ScriptedStrategy::Script{{0, {1, 0}}, {2, {0, 1}}}
            : ScriptedStrategy::Script{{0, {0, 1}}, {2, {1, 0}}}};
        const auto result = constrainedEngine().run(strategy, universe, data);
        ASSERT_EQ(result.fills().size(), sell_first ? 3u : 2u);
        const auto& opening = result.fills()[0];
        EXPECT_EQ(opening.orderId(), OrderId{1});
        EXPECT_EQ(opening.instrument(), InstrumentIndex{sell_first ? 0u : 1u});
        EXPECT_EQ(opening.barIndex(), 1u);
        EXPECT_DOUBLE_EQ(opening.quantity(), 100);
        const auto& sale = result.fills()[1];
        EXPECT_EQ(sale.orderId(), OrderId{sell_first ? 2u : 3u});
        EXPECT_EQ(sale.instrument(), opening.instrument());
        EXPECT_EQ(sale.barIndex(), 3u);
        EXPECT_EQ(sale.date(), data.date(3));
        EXPECT_DOUBLE_EQ(sale.quantity(), -100);
        if (sell_first) {
            EXPECT_TRUE(result.rejections().empty());
            EXPECT_EQ(result.fills()[2].orderId(), OrderId{3});
            EXPECT_EQ(result.fills()[2].instrument(), InstrumentIndex{1});
            EXPECT_EQ(result.fills()[2].barIndex(), 3u);
            EXPECT_EQ(result.fills()[2].date(), data.date(3));
            EXPECT_DOUBLE_EQ(result.fills()[2].quantity(), 100);
            EXPECT_DOUBLE_EQ(result.finalValuation().cash, 0);
        } else {
            ASSERT_EQ(result.rejections().size(), 1u);
            expectRejection(result, 0, 2, 0, 3);
            EXPECT_DOUBLE_EQ(result.finalValuation().cash, kCash);
            EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 0);
        }
        EXPECT_DOUBLE_EQ(result.finalValuation().equity, kCash);
    }
}
TEST(TradingConstraintIntegrationTest, NewTargetAfterRejectionCanTrade) {
    ScriptedStrategy strategy{{{0, {1}}, {2, {0.5}}}};
    const auto result = constrainedEngine().run(strategy, makeUniverse(), singleInstrumentData());
    ASSERT_EQ(result.rejections().size(), 1u);
    expectRejection(result, 0, 1, 0, 1);
    ASSERT_EQ(result.fills().size(), 1u);
    const auto& fill = result.fills()[0];
    EXPECT_EQ(fill.orderId(), OrderId{2});
    EXPECT_EQ(fill.barIndex(), 3u);
    EXPECT_NEAR(fill.quantity(), 5000.0 / 110, kEpsilon);
    EXPECT_DOUBLE_EQ(fill.price(), 108);
    EXPECT_NEAR(result.finalValuation().cash, kCash - 5000.0 / 110 * 108, 1e-6);
}
TEST(TradingConstraintIntegrationTest, RejectsShortOpeningAndReversalWithoutFees) {
    const auto model = ExecutionModel{NoSlippage{}, ProportionalCommission{2}};
    ScriptedStrategy shorting{{{0, {-0.5}}}};
    const auto short_result = constrainedEngine().run(
        shorting, makeUniverse(), singleInstrumentData(kFlat), model);
    EXPECT_TRUE(short_result.fills().empty());
    ASSERT_EQ(short_result.rejections().size(), 1u);
    expectRejection(short_result, 0, 1, 0, 1, OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
    EXPECT_DOUBLE_EQ(short_result.finalValuation().total_fees, 0);
    ScriptedStrategy reversing{{{0, {0.5}}, {2, {-0.5}}}};
    const auto result = constrainedEngine().run(
        reversing, makeUniverse(), singleInstrumentData(kFlat), model);
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.rejections().size(), 1u);
    expectRejection(result, 0, 2, 0, 3, OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED);
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 1);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 5000);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 4999);
}
TEST(TradingConstraintIntegrationTest, LastBarOrderIsNotRejectedOrCharged) {
    ScriptedStrategy strategy{{{4, {-1}}}};
    const auto result = constrainedEngine().run(
        strategy, makeUniverse(), singleInstrumentData(),
        ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2}});
    EXPECT_TRUE(result.fills().empty());
    EXPECT_TRUE(result.rejections().empty());
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, kCash);
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 0);
}
TEST(TradingConstraintIntegrationTest, RepeatedRunsIsolateFillsAndRejections) {
    const auto engine = constrainedEngine();
    ScriptedStrategy first{{{0, {1}}, {2, {0.5}}}};
    ScriptedStrategy second = first;
    const auto a = engine.run(first, makeUniverse(), singleInstrumentData());
    const auto b = engine.run(second, makeUniverse(), singleInstrumentData());
    ASSERT_EQ(a.rejections().size(), 1u);
    ASSERT_EQ(b.rejections().size(), 1u);
    expectRejection(a, 0, 1, 0, 1);
    expectRejection(b, 0, 1, 0, 1);
    ASSERT_EQ(a.fills().size(), 1u);
    ASSERT_EQ(b.fills().size(), 1u);
    EXPECT_EQ(a.fills()[0].orderId(), b.fills()[0].orderId());
    EXPECT_DOUBLE_EQ(a.fills()[0].quantity(), b.fills()[0].quantity());
    ASSERT_EQ(a.numBars(), b.numBars());
    for (std::size_t i = 0; i < a.numBars(); ++i)
        EXPECT_DOUBLE_EQ(a.equityCurve()[i], b.equityCurve()[i]);
}
TEST(TradingConstraintIntegrationTest, InvalidModeFailsAtEngineConstruction) {
    BacktestConfig config;
    config.trading_constraint_mode = static_cast<TradingConstraintMode>(99);
    EXPECT_THROW(BacktestEngine{config}, std::invalid_argument);
}

TEST(TradingConstraintIntegrationTest, EarlierCommissionReducesLaterBuyingPower) {
    const auto data = makeMarketData({kFlat, kFlat}, {"AAPL", "MSFT"});
    const auto universe = makeUniverse({"AAPL", "MSFT"});
    ScriptedStrategy strategy{{{0, {0.5, 0.5}}}};
    const auto result = constrainedEngine().run(strategy, universe, data,
        ExecutionModel{NoSlippage{}, ProportionalCommission{2}});
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.rejections().size(), 1u);
    expectRejection(result, 0, 2, 1, 1);
    EXPECT_DOUBLE_EQ(result.fills()[0].fee(), 1);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 4999);
    EXPECT_DOUBLE_EQ(result.finalValuation().equity, 9999);
    EXPECT_DOUBLE_EQ(result.finalValuation().total_fees, 1);
    Account replay = Account::forUniverse(kCash, universe);
    for (const auto& fill : result.executionLog().fills()) replay.applyFill(fill);
    EXPECT_DOUBLE_EQ(replay.cash(), result.finalValuation().cash);
    EXPECT_DOUBLE_EQ(replay.totalFees(), result.finalValuation().total_fees);
    EXPECT_DOUBLE_EQ(replay.position(InstrumentIndex{0}).quantity(), 50);
    EXPECT_DOUBLE_EQ(replay.position(InstrumentIndex{1}).quantity(), 0);
}

namespace {
struct OverfillingExecution {
    std::vector<Fill> execute(const PendingOrderBook& book,
                             const HistoricalMarketData& data,
                             const InstrumentUniverse&, std::size_t bar) const {
        if (book.empty()) return {};
        const auto& state = book.orders().front();
        // Both malformed (overfill) and unaffordable. This must throw,
        // rather than being hidden as a routine insufficient-cash rejection.
        return {Fill{state.orderId(), state.instrument(), 1000, 100, 0, data.date(bar), bar}};
    }
};
}
TEST(TradingConstraintIntegrationTest, MalformedCandidateIsNotAnEconomicRejection) {
    ScriptedStrategy strategy{{{0, {0.5}}}};
    EXPECT_THROW((void)constrainedEngine().run(strategy, makeUniverse(),
                 singleInstrumentData(kFlat), OverfillingExecution{}), std::runtime_error);
}
