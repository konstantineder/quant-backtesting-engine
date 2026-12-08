#include "strategy/graph_strategy.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"
#include "strategy/strategy_policy.hpp"
#include "backtesting/backtest_engine.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

static_assert(StrategyPolicy<GraphStrategy>);

namespace {

HistoricalMarketData strategyData(const std::vector<double>& closes,
                                  const std::vector<double>& volumes = {}) {
    const auto rows = static_cast<Eigen::Index>(closes.size());
    OHLCVData bars;
    bars.open = MarketMatrix(rows, 2);
    bars.high = MarketMatrix(rows, 2);
    bars.low = MarketMatrix(rows, 2);
    bars.close = MarketMatrix(rows, 2);
    bars.volume = MarketMatrix(rows, 2);
    std::vector<Date> dates;
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    for (Eigen::Index t = 0; t < rows; ++t) {
        dates.push_back(start + std::chrono::days{t});
        for (Eigen::Index col = 0; col < 2; ++col) {
            const double close = closes[t] + (col == 0 ? 50.0 : 0.0);
            bars.close(t, col) = close;
            bars.open(t, col) = close + 2.0;
            bars.high(t, col) = close + 3.0;
            bars.low(t, col) = close - 1.0;
            bars.volume(t, col) = volumes.empty() ? 1000.0 : volumes[t];
        }
    }
    return HistoricalMarketData{dates, {"MSFT", "AAPL"}, bars};
}

InstrumentRegistry strategyRegistry() {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    registry.registerInstrument(Equity{"MSFT", "MSFT"});
    return registry;
}

std::shared_ptr<const CompiledStrategyGraph> strategyPlan(
    StrategyGraph graph, TargetKind kind, EmissionMode mode,
    NodeId aapl, NodeId msft, std::optional<NodeId> guard = std::nullopt
) {
    const auto registry = strategyRegistry();
    const InstrumentUniverse universe{{InstrumentId{"MSFT"}, InstrumentId{"AAPL"}}, registry};
    // Deliberately reverse output declarations relative to the universe.
    graph.setOutputDefinition({kind,
        {{InstrumentId{"AAPL"}, aapl}, {InstrumentId{"MSFT"}, msft}}, guard, mode});
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}

void expectTarget(const StrategyDecision& decision, TargetKind kind,
                  double msft, double aapl) {
    ASSERT_TRUE(decision.has_value());
    EXPECT_EQ(std::holds_alternative<TargetWeights>(*decision), kind == TargetKind::WEIGHTS);
    std::visit([&](const auto& target) {
        ASSERT_EQ(target.size(), 2u);
        EXPECT_DOUBLE_EQ(target[0], msft);
        EXPECT_DOUBLE_EQ(target[1], aapl);
    }, *decision);
}

struct ThresholdReference {
    TargetKind kind;
    EmissionMode mode;
    std::optional<bool> previous;

    StrategyDecision onBar(const StrategyContext& context) {
        const bool active = context.close(1) > 100.0;
        if (mode == EmissionMode::ON_CHANGE && previous && *previous == active) {
            return std::nullopt;
        }
        previous = active;
        if (kind == TargetKind::WEIGHTS) {
            return PortfolioTarget{TargetWeights{0.0, active ? 0.5 : 0.0}};
        }
        return PortfolioTarget{TargetQuantities{0.0, active ? 2.0 : 0.0}};
    }
};

} // namespace

TEST(GraphStrategyTest, NullPlanIsRejected) {
    EXPECT_THROW((void)GraphStrategy{nullptr}, std::invalid_argument);
}

TEST(GraphStrategyTest, KeepsUniverseOrderConvertsIntegersAndPreservesRawTargets) {
    const auto data = strategyData({100.0});
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        StrategyGraph graph;
        const auto aapl = graph.add(ConstantNode{std::int64_t{-3}});
        const auto msft = graph.add(ConstantNode{1.25});
        GraphStrategy strategy{strategyPlan(graph, kind, EmissionMode::ON_CHANGE, aapl, msft)};
        expectTarget(strategy.onBar(StrategyContext{data, 0}), kind, 1.25, -3.0);
    }
}

TEST(GraphStrategyTest, EmissionModesHandleInitialZeroUnchangedChangedAndFlattenTargets) {
    const auto data = strategyData({100, 100, 100, 100, 100}, {0, 0, 2, 2, 0});
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto mode : {EmissionMode::ON_CHANGE, EmissionMode::EVERY_BAR}) {
            StrategyGraph graph;
            const auto target = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
            const auto zero = graph.add(ConstantNode{std::int64_t{0}});
            GraphStrategy strategy{strategyPlan(graph, kind, mode, target, zero)};
            const std::array expected{0.0, 0.0, 2.0, 2.0, 0.0};
            for (std::size_t bar = 0; bar < expected.size(); ++bar) {
                const auto decision = strategy.onBar(StrategyContext{data, bar});
                if (mode == EmissionMode::ON_CHANGE && (bar == 1 || bar == 3)) {
                    EXPECT_FALSE(decision);
                } else {
                    expectTarget(decision, kind, 0.0, expected[bar]);
                }
            }
        }
    }
}

TEST(GraphStrategyTest, ExplicitTrueAndFalseConditionsApplyToBothModes) {
    const auto data = strategyData({100, 100});
    for (auto mode : {EmissionMode::ON_CHANGE, EmissionMode::EVERY_BAR}) {
        for (bool allowed : {false, true}) {
            StrategyGraph graph;
            const auto target = graph.add(ConstantNode{1.0});
            const auto guard = graph.add(ConstantNode{allowed});
            GraphStrategy strategy{strategyPlan(graph, TargetKind::WEIGHTS, mode, target, target, guard)};
            for (std::size_t bar = 0; bar < 2; ++bar) {
                const auto decision = strategy.onBar(StrategyContext{data, bar});
                if (allowed && (bar == 0 || mode == EmissionMode::EVERY_BAR)) {
                    expectTarget(decision, TargetKind::WEIGHTS, 1.0, 1.0);
                } else {
                    EXPECT_FALSE(decision);
                }
            }
        }
    }
}

TEST(GraphStrategyTest, FirstEmissionCanBeDelayedByCondition) {
    const auto data = strategyData({100, 100, 100}, {0, 0, 1});
    StrategyGraph graph;
    const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
    const auto zero = graph.add(ConstantNode{0.0});
    const auto guard = graph.add(CompareNode{ComparisonOperator::GREATER, volume, zero});
    GraphStrategy strategy{strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, zero, zero, guard)};
    EXPECT_FALSE(strategy.onBar(StrategyContext{data, 0}));
    EXPECT_FALSE(strategy.onBar(StrategyContext{data, 1}));
    expectTarget(strategy.onBar(StrategyContext{data, 2}), TargetKind::WEIGHTS, 0.0, 0.0);
}

TEST(GraphStrategyTest, SuppressedTargetsNeverReplaceLastEmittedTarget) {
    for (double final_price : {10.0, 20.0}) {
        const auto data = strategyData({10, 20, final_price}, {1, 0, 1});
        StrategyGraph graph;
        const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
        const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
        const auto zero = graph.add(ConstantNode{0.0});
        const auto guard = graph.add(CompareNode{ComparisonOperator::GREATER, volume, zero});
        GraphStrategy strategy{strategyPlan(graph, TargetKind::QUANTITIES, EmissionMode::ON_CHANGE, price, zero, guard)};
        expectTarget(strategy.onBar(StrategyContext{data, 0}), TargetKind::QUANTITIES, 0, 10);
        EXPECT_FALSE(strategy.onBar(StrategyContext{data, 1}));
        const auto decision = strategy.onBar(StrategyContext{data, 2});
        if (final_price == 10.0) {
            EXPECT_FALSE(decision);
        } else {
            expectTarget(decision, TargetKind::QUANTITIES, 0, 20);
        }
    }
}

TEST(GraphStrategyTest, OnChangeComparesConvertedDoublesExactly) {
    const auto data = strategyData({100, 100}, {0, 1});
    for (bool integer_precision_case : {false, true}) {
        StrategyGraph graph;
        const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
        const auto zero = graph.add(ConstantNode{0.0});
        const auto condition = graph.add(CompareNode{ComparisonOperator::GREATER, volume, zero});
        const auto first = graph.add(ConstantNode{integer_precision_case
            ? ScalarValue{std::int64_t{9007199254740992}} : ScalarValue{1.0}});
        const auto second = graph.add(ConstantNode{integer_precision_case
            ? ScalarValue{std::int64_t{9007199254740993}}
            : ScalarValue{std::nextafter(1.0, 2.0)}});
        const auto target = graph.add(WhereNode{condition, second, first});
        GraphStrategy strategy{strategyPlan(graph, TargetKind::QUANTITIES, EmissionMode::ON_CHANGE, target, zero)};
        ASSERT_TRUE(strategy.onBar(StrategyContext{data, 0}));
        // Adjacent integers above 2^53 convert to the same double; adjacent
        // doubles remain different without an approximate equality threshold.
        EXPECT_EQ(strategy.onBar(StrategyContext{data, 1}).has_value(), !integer_precision_case);
    }
}

TEST(GraphStrategyTest, PositiveAndNegativeZeroAreTheSameTarget) {
    const auto data = strategyData({100, 100}, {0, 1});
    StrategyGraph graph;
    const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
    const auto positive = graph.add(ConstantNode{0.0});
    const auto negative = graph.add(ConstantNode{-0.0});
    const auto condition = graph.add(CompareNode{ComparisonOperator::GREATER, volume, positive});
    const auto target = graph.add(WhereNode{condition, negative, positive});
    GraphStrategy strategy{strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, target, positive)};
    expectTarget(strategy.onBar(StrategyContext{data, 0}), TargetKind::WEIGHTS, 0, 0);
    EXPECT_FALSE(strategy.onBar(StrategyContext{data, 1}));
}

TEST(GraphStrategyTest, FalseEmissionConditionDoesNotSuppressEvaluationErrors) {
    const auto data = strategyData({100});
    StrategyGraph graph;
    const auto zero = graph.add(ConstantNode{0.0});
    const auto one = graph.add(ConstantNode{1.0});
    const auto guard = graph.add(ConstantNode{false});
    (void)graph.add(DivideNode{one, zero});
    GraphStrategy strategy{strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, zero, zero, guard)};
    EXPECT_THROW((void)strategy.onBar(StrategyContext{data, 0}), std::domain_error);
}

TEST(GraphStrategyTest, EvaluationErrorPreservesLastEmission) {
    const auto data = strategyData({100, 100, 100}, {1, 0, 1});
    StrategyGraph graph;
    const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
    const auto one = graph.add(ConstantNode{1.0});
    const auto zero = graph.add(ConstantNode{0.0});
    const auto ratio = graph.add(DivideNode{one, volume});
    GraphStrategy strategy{strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, ratio, zero)};
    expectTarget(strategy.onBar(StrategyContext{data, 0}), TargetKind::WEIGHTS, 0, 1);
    EXPECT_THROW((void)strategy.onBar(StrategyContext{data, 1}), std::domain_error);
    EXPECT_FALSE(strategy.onBar(StrategyContext{data, 2}));
}

TEST(GraphStrategyTest, StrategiesHaveIndependentParametersAndEmissionState) {
    const auto data = strategyData({100, 100});
    StrategyGraph graph;
    const auto parameter = graph.addParameter({"target", 0.5});
    const auto target = graph.add(ParameterNode{parameter});
    const auto zero = graph.add(ConstantNode{0.0});
    auto plan = strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, target, zero);
    const std::array overrides{ParameterOverride{"target", 0.25}};
    GraphStrategy first{plan};
    GraphStrategy second{plan, overrides};
    plan.reset();
    expectTarget(first.onBar(StrategyContext{data, 0}), TargetKind::WEIGHTS, 0, 0.5);
    expectTarget(second.onBar(StrategyContext{data, 0}), TargetKind::WEIGHTS, 0, 0.25);
    EXPECT_FALSE(first.onBar(StrategyContext{data, 1}));
    EXPECT_FALSE(second.onBar(StrategyContext{data, 1}));
}

TEST(GraphStrategyTest, MatchesNativeTargetsFillsAndEquityUnderNextBarExecution) {
    const auto data = strategyData({99, 101, 102, 98, 97, 103, 104});
    const auto registry = strategyRegistry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto mode : {EmissionMode::ON_CHANGE, EmissionMode::EVERY_BAR}) {
            StrategyGraph graph;
            const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
            const auto threshold = graph.add(ConstantNode{100.0});
            const auto condition = graph.add(CompareNode{ComparisonOperator::GREATER, price, threshold});
            const auto invested = graph.add(ConstantNode{kind == TargetKind::WEIGHTS ? 0.5 : 2.0});
            const auto zero = graph.add(ConstantNode{0.0});
            const auto target = graph.add(WhereNode{condition, invested, zero});
            const auto plan = strategyPlan(graph, kind, mode, target, zero);

            GraphStrategy signals{plan};
            ThresholdReference native_signals{kind, mode, std::nullopt};
            for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
                const StrategyContext context{data, bar};
                const auto expected = native_signals.onBar(context);
                const auto actual = signals.onBar(context);
                ASSERT_EQ(actual.has_value(), expected.has_value());
                if (expected) {
                    std::visit([&](const auto& values) {
                        expectTarget(actual, kind, values[0], values[1]);
                    }, *expected);
                }
            }

            const BacktestEngine engine{BacktestConfig{}};
            GraphStrategy compiled{plan};
            ThresholdReference native{kind, mode, std::nullopt};
            const auto actual = engine.run(compiled, universe, data);
            const auto expected = engine.run(native, universe, data);
            ASSERT_EQ(actual.equityCurve().size(), expected.equityCurve().size());
            for (std::size_t i = 0; i < actual.numBars(); ++i) {
                EXPECT_DOUBLE_EQ(actual.equityCurve()[i], expected.equityCurve()[i]);
            }
            ASSERT_EQ(actual.fills().size(), expected.fills().size());
            ASSERT_GE(actual.fills().size(), 3u);
            EXPECT_EQ(actual.fills()[0].barIndex(), 2u); // Signal on bar 1, fill on bar 2.
            EXPECT_DOUBLE_EQ(actual.fills()[0].price(), data.bar(2, 1).open);
            for (std::size_t i = 0; i < actual.fills().size(); ++i) {
                const auto& a = actual.fills()[i];
                const auto& e = expected.fills()[i];
                EXPECT_EQ(a.orderId(), e.orderId());
                EXPECT_EQ(a.instrument(), e.instrument());
                EXPECT_EQ(a.barIndex(), e.barIndex());
                EXPECT_EQ(a.date(), e.date());
                EXPECT_DOUBLE_EQ(a.quantity(), e.quantity());
                EXPECT_DOUBLE_EQ(a.price(), e.price());
                EXPECT_DOUBLE_EQ(a.fee(), e.fee());
            }
            EXPECT_DOUBLE_EQ(actual.finalValuation().equity, expected.finalValuation().equity);
        }
    }
}

TEST(GraphStrategyTest, FreshInstancesProduceIndependentRepeatedEngineRuns) {
    const auto data = strategyData({100, 101, 102});
    const auto registry = strategyRegistry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    StrategyGraph graph;
    const auto parameter = graph.addParameter({"target", 0.5});
    const auto target = graph.add(ParameterNode{parameter});
    const auto zero = graph.add(ConstantNode{0.0});
    const auto plan = strategyPlan(graph, TargetKind::WEIGHTS, EmissionMode::ON_CHANGE, target, zero);
    const BacktestEngine engine{BacktestConfig{}};
    GraphStrategy first{plan};
    const auto original = engine.run(first, universe, data);
    GraphStrategy fresh{plan};
    const auto repeated = engine.run(fresh, universe, data);
    ASSERT_FALSE(original.fills().empty());
    ASSERT_EQ(original.fills().size(), repeated.fills().size());
    ASSERT_EQ(original.numBars(), repeated.numBars());
    for (std::size_t i = 0; i < original.numBars(); ++i) {
        EXPECT_DOUBLE_EQ(original.equityCurve()[i], repeated.equityCurve()[i]);
    }
    for (std::size_t i = 0; i < original.fills().size(); ++i) {
        EXPECT_EQ(original.fills()[i].barIndex(), repeated.fills()[i].barIndex());
        EXPECT_DOUBLE_EQ(original.fills()[i].quantity(), repeated.fills()[i].quantity());
        EXPECT_DOUBLE_EQ(original.fills()[i].price(), repeated.fills()[i].price());
    }
}
