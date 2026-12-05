#include "backtesting/backtest_engine.hpp"
#include "execution/liquidity_policy.hpp"
#include "execution/slippage/fixed_bps_slippage.hpp"
#include "execution/commission/proportional_commission.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include <type_traits>
#include <limits>
#include <stdexcept>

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
        const auto it = decisions_.find(context.currentIndex());
        if (it == decisions_.end()) return std::nullopt;
        return PortfolioTarget{TargetWeights{it->second}};
    }
private:
    Decisions decisions_;
};
BacktestConfig config() {
    BacktestConfig result;
    result.initial_cash = 1000;
    return result;
}

class ImmovableStrategy {
public:
    explicit ImmovableStrategy(Script::Decisions decisions) : script_(std::move(decisions)) {}
    ImmovableStrategy(const ImmovableStrategy&) = delete;
    ImmovableStrategy& operator=(const ImmovableStrategy&) = delete;
    ImmovableStrategy(ImmovableStrategy&&) = delete;
    ImmovableStrategy& operator=(ImmovableStrategy&&) = delete;
    StrategyDecision onBar(const StrategyContext& context) {
        ++calls;
        return script_.onBar(context);
    }
    std::size_t calls = 0;
private:
    Script script_;
};

struct MissingOnBar {};
struct OldSignature { bool onBar(const StrategyContext&, TargetWeights&) { return false; } };
struct WrongReturn { void onBar(const StrategyContext&) {} };
struct ConvertibleReturn { PortfolioTarget onBar(const StrategyContext&) { return TargetWeights{}; } };
struct MutableContext { StrategyDecision onBar(StrategyContext&) { return std::nullopt; } };
struct PrivateOnBar {
private:
    StrategyDecision onBar(const StrategyContext&) { return std::nullopt; }
};

template<typename T>
concept EngineAccepts = requires(const BacktestEngine& engine, T& strategy,
                                const InstrumentUniverse& instruments,
                                const HistoricalMarketData& data) {
    { engine.run(strategy, instruments, data) } -> std::same_as<BacktestResult>;
};

static_assert(StrategyPolicy<Script>);
static_assert(StrategyPolicy<SmaCrossoverStrategy>);
static_assert(StrategyPolicy<ImmovableStrategy>);
static_assert(!std::is_polymorphic_v<Script>);
static_assert(!std::is_polymorphic_v<SmaCrossoverStrategy>);
static_assert(!std::is_copy_constructible_v<ImmovableStrategy>);
static_assert(!std::is_move_constructible_v<ImmovableStrategy>);
static_assert(!std::is_default_constructible_v<ImmovableStrategy>);
static_assert(!StrategyPolicy<MissingOnBar>);
static_assert(!StrategyPolicy<OldSignature>);
static_assert(!StrategyPolicy<WrongReturn>);
static_assert(!StrategyPolicy<ConvertibleReturn>);
static_assert(!StrategyPolicy<MutableContext>);
static_assert(!StrategyPolicy<PrivateOnBar>);
static_assert(EngineAccepts<Script>);
static_assert(EngineAccepts<ImmovableStrategy>);
static_assert(!EngineAccepts<MissingOnBar>);
static_assert(!EngineAccepts<OldSignature>);
static_assert(!EngineAccepts<WrongReturn>);
static_assert(!EngineAccepts<ConvertibleReturn>);

// Explicit policy injection must require neither a default constructor nor a copy.
class ImmovableExecution {
public:
    explicit ImmovableExecution(double bps) : model_(FixedBpsSlippage{bps}, NoCommission{}) {}
    ImmovableExecution(const ImmovableExecution&) = delete;
    ImmovableExecution& operator=(const ImmovableExecution&) = delete;
    ImmovableExecution(ImmovableExecution&&) = delete;
    std::vector<Fill> execute(const PendingOrderBook& book, const HistoricalMarketData& data,
                              const InstrumentUniverse& instruments, std::size_t bar) const {
        return model_.execute(book, data, instruments, bar);
    }
private:
    ExecutionModel<FixedBpsSlippage, NoCommission> model_;
};
static_assert(ExecutionPolicy<ImmovableExecution>);
} // namespace

TEST(StrategyPolicyTest, NativeBuyAndHoldUsesNextBarAndEmitsNoDuplicateTrades) {
    Script strategy{{{0,{.5}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_EQ(result.fills()[0].barIndex(), 1u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 5);
    EXPECT_DOUBLE_EQ(result.fills()[0].price(), 100);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 500);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 500);
}

TEST(StrategyPolicyTest, NativeHoldAndExplicitZeroTargetRemainDistinct) {
    Script holding{{{0,{.5}}}};
    Script flattening{{{0,{.5}}, {2,{0}}}};
    const BacktestEngine engine{config()};
    const auto held = engine.run(holding, universe(), market());
    const auto flat = engine.run(flattening, universe(), market());
    ASSERT_EQ(held.fills().size(), 1u);
    ASSERT_EQ(flat.fills().size(), 2u);
    EXPECT_EQ(flat.fills()[1].barIndex(), 3u);
    EXPECT_DOUBLE_EQ(flat.fills()[1].quantity(), -5);
    EXPECT_DOUBLE_EQ(held.finalValuation().position_market_value, 500);
    EXPECT_DOUBLE_EQ(flat.finalValuation().position_market_value, 0);
}

TEST(StrategyPolicyTest, ImmovableNonDefaultConstructibleStrategyRunsByReference) {
    ImmovableStrategy strategy{Script::Decisions{{0,{.5}}, {2,{0}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
    EXPECT_EQ(strategy.calls, 5u); // The caller-owned instance was used.
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 1000);
}

TEST(StrategyPolicyTest, NativeStrategyAcceptsConfiguredTradingCostPolicies) {
    Script strategy{{{0,{.5}}}};
    const auto execution = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_NEAR(result.fills()[0].quantity(), 5, 1e-12);
    EXPECT_NEAR(result.fills()[0].price(), 100.1, 1e-12);
    EXPECT_NEAR(result.fills()[0].fee(), .1001, 1e-12);
    EXPECT_NEAR(result.finalValuation().equity, 999.3999, 1e-9);
}

TEST(StrategyPolicyTest, BothStrategyAndExecutionMayBeImmovable) {
    ImmovableStrategy strategy{Script::Decisions{{0,{.5}}}};
    const ImmovableExecution execution{10};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    EXPECT_EQ(strategy.calls, 5u);
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_NEAR(result.fills()[0].price(), 100.1, 1e-12);
}

TEST(StrategyPolicyTest, NativeStrategyWorksWithPartialFillPolicy) {
    ImmovableStrategy strategy{Script::Decisions{{0,{1}}}};
    const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                         PreviousBarVolumeParticipation{.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    EXPECT_EQ(strategy.calls, 5u);
    ASSERT_EQ(result.fills().size(), 4u);
    for (const auto& fill : result.fills()) EXPECT_DOUBLE_EQ(fill.quantity(), 2);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 800);
}

TEST(StrategyPolicyTest, StrategyExceptionsPropagateAndDoNotContaminateNextRun) {
    struct ThrowingStrategy {
        StrategyDecision onBar(const StrategyContext&) {
            throw std::runtime_error("strategy failed");
        }
    };
    const BacktestEngine engine{config()};
    ThrowingStrategy throwing;
    EXPECT_THROW((void)engine.run(throwing, universe(), market()), std::runtime_error);
    Script passive;
    const auto result = engine.run(passive, universe(), market());
    EXPECT_TRUE(result.fills().empty());
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 1000);
}

namespace {
// No padding/truncation: malformed complete targets must reach validation.
class TargetScript {
public:
    using Decisions = std::map<std::size_t, PortfolioTarget>;
    explicit TargetScript(Decisions decisions) : decisions_(std::move(decisions)) {}
    StrategyDecision onBar(const StrategyContext& context) {
        const auto it = decisions_.find(context.currentIndex());
        if (it == decisions_.end()) return std::nullopt;
        return it->second;
    }
private:
    Decisions decisions_;
};
static_assert(StrategyPolicy<TargetScript>);
}

TEST(StrategyDecisionTest, QuantityTargetIsIndependentOfInitialEquity) {
    for (double cash : {1000.0, 2000.0}) {
        auto cfg = config(); cfg.initial_cash = cash;
        TargetScript strategy{{{0, TargetQuantities{3}}}};
        const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
        ASSERT_EQ(result.fills().size(), 1u);
        EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 3);
        EXPECT_EQ(result.fills()[0].barIndex(), 1u);
        EXPECT_DOUBLE_EQ(result.finalValuation().cash, cash - 300);
        EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 300);
    }
}

TEST(StrategyDecisionTest, RepeatedQuantityTargetsDoNotCreateDuplicateOrders) {
    TargetScript strategy{{{0, TargetQuantities{3}}, {1, TargetQuantities{3}},
                            {2, TargetQuantities{3}}, {3, TargetQuantities{3}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 3);
}

TEST(StrategyDecisionTest, NegativeQuantityTargetReversesPosition) {
    TargetScript strategy{{{0, TargetQuantities{3}}, {2, TargetQuantities{-2}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 3);
    EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), -5); // target -2 minus current +3
    EXPECT_EQ(result.fills()[1].barIndex(), 3u);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, -200);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash, 1200);
}

TEST(StrategyDecisionTest, SwitchingBetweenWeightAndQuantityTargetsUsesTheirOwnSemantics) {
    TargetScript strategy{{{0, TargetWeights{.5}}, {1, TargetQuantities{8}},
                            {2, TargetWeights{.2}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market());
    ASSERT_EQ(result.fills().size(), 3u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 5);
    EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), 3);
    EXPECT_DOUBLE_EQ(result.fills()[2].quantity(), -6);
    for (std::size_t i = 0; i < 3; ++i) EXPECT_EQ(result.fills()[i].barIndex(), i+1);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 200);
}

TEST(StrategyDecisionTest, HoldPreservesPartialPendingQuantity) {
    TargetScript strategy{{{0, TargetQuantities{10}}}};
    const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                         PreviousBarVolumeParticipation{.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    ASSERT_EQ(result.fills().size(), 4u);
    for (const auto& fill : result.fills()) {
        EXPECT_DOUBLE_EQ(fill.quantity(), 2);
        EXPECT_EQ(fill.orderId(), OrderId{1});
    }
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 800);
}

TEST(StrategyDecisionTest, RepeatedQuantityTargetsIncludePendingExposure) {
    TargetScript strategy{{{0, TargetQuantities{10}}, {1, TargetQuantities{10}},
                            {2, TargetQuantities{10}}, {3, TargetQuantities{10}}}};
    const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                         PreviousBarVolumeParticipation{.1}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    ASSERT_EQ(result.fills().size(), 4u);
    for (const auto& fill : result.fills()) {
        EXPECT_DOUBLE_EQ(fill.quantity(), 2);
        EXPECT_EQ(fill.orderId(), OrderId{1});
    }
}

TEST(StrategyDecisionTest, ZeroTargetsOfEitherTypeCancelResidualOrdersAndFlatten) {
    for (bool weights : {true, false}) {
        const PortfolioTarget zero = weights ? PortfolioTarget{TargetWeights{0}}
                                             : PortfolioTarget{TargetQuantities{0}};
        TargetScript strategy{{{0, TargetQuantities{10}}, {1, zero}}};
        const auto execution = ExecutionModel{NoSlippage{}, NoCommission{},
                                             PreviousBarVolumeParticipation{.1}};
        const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
        ASSERT_EQ(result.fills().size(), 2u);
        EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 2);
        EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), -2);
        EXPECT_EQ(result.fills()[1].barIndex(), 2u);
        EXPECT_EQ(result.fills()[1].orderId(), OrderId{2});
        EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 0);
    }
}

TEST(StrategyDecisionTest, RejectsInvalidCompleteTargetsInsteadOfTreatingThemAsHold) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<PortfolioTarget> invalid{
        TargetWeights{}, TargetQuantities{}, TargetWeights{1, 0}, TargetQuantities{1, 0},
        TargetWeights{nan}, TargetQuantities{nan}, TargetWeights{inf}, TargetQuantities{inf},
        TargetWeights{-inf}, TargetQuantities{-inf}
    };
    for (const auto& target : invalid) {
        TargetScript strategy{{{0, target}}};
        EXPECT_THROW((void)BacktestEngine{config()}.run(strategy, universe(), market()),
                     std::invalid_argument);
    }
}

TEST(StrategyDecisionTest, QuantityTargetsCoverAllInstrumentsWithSignedPositions) {
    TargetScript strategy{{{0, TargetQuantities{3,-2}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe({"EQ","OTHER"}),
                                                     market({kFlat,kFlat}, {"EQ","OTHER"}));
    ASSERT_EQ(result.fills().size(), 2u);
    EXPECT_EQ(result.fills()[0].instrument(), InstrumentIndex{0});
    EXPECT_EQ(result.fills()[1].instrument(), InstrumentIndex{1});
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 3);
    EXPECT_DOUBLE_EQ(result.fills()[1].quantity(), -2);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 100);
}

TEST(StrategyDecisionTest, QuantityTargetsAreContractUnitsNotMultiplierAdjustedUnits) {
    TargetScript strategy{{{0, TargetQuantities{.5}}}};
    const auto result = BacktestEngine{config()}.run(strategy, universe({"OPT"}),
                                                     market({kFlat}, {"OPT"}));
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), .5);
    EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value, 5000);
}

TEST(StrategyDecisionTest, QuantityTargetsStillRespectCashConstraints) {
    auto cfg = config(); cfg.trading_constraint_mode = TradingConstraintMode::CASH_ONLY;
    TargetScript strategy{{{0, TargetQuantities{11}}}};
    const auto result = BacktestEngine{cfg}.run(strategy, universe(), market());
    EXPECT_TRUE(result.fills().empty());
    ASSERT_EQ(result.rejections().size(), 1u);
    EXPECT_EQ(result.rejections()[0].reason, OrderRejectionReason::INSUFFICIENT_CASH);
}

TEST(StrategyDecisionTest, ExplicitQuantityTargetRetainsTradingCostAccounting) {
    TargetScript strategy{{{0, TargetQuantities{3}}}};
    const auto execution = ExecutionModel{FixedBpsSlippage{10}, ProportionalCommission{2}};
    const auto result = BacktestEngine{config()}.run(strategy, universe(), market(), execution);
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_DOUBLE_EQ(result.fills()[0].quantity(), 3);
    EXPECT_NEAR(result.fills()[0].price(), 100.1, 1e-12);
    EXPECT_NEAR(result.fills()[0].fee(), .06006, 1e-12);
    EXPECT_NEAR(result.finalValuation().equity, 999.63994, 1e-9);
}
