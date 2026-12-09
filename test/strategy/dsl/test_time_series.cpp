#include "strategy/dsl/graph_builder.hpp"
#include "strategy/dsl/time_series.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph_strategy.hpp"

#include <gtest/gtest.h>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace strategy::dsl;

namespace {
HistoricalMarketData seriesData(const std::vector<double>& prices) {
    OHLCVData bars;
    bars.close = MarketMatrix(prices.size(), 1);
    std::vector<Date> dates;
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    for (std::size_t i = 0; i < prices.size(); ++i) {
        bars.close(i, 0) = prices[i];
        dates.push_back(start + std::chrono::days{i});
    }
    bars.open = bars.close;
    bars.high = bars.close;
    bars.low = bars.close;
    bars.volume = bars.close;
    return HistoricalMarketData{dates, {"AAPL"}, bars};
}

std::shared_ptr<const CompiledStrategyGraph> seriesPlan(StrategyGraph& graph, NodeId target) {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}}, registry};
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, target}}, std::nullopt, EmissionMode::ON_CHANGE});
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}
}

TEST(TimeSeriesDSLTest, ConstructsGenericNodesWithDefaultsAndCompilesToTypedPools) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto previous = lag(price);
    const auto mean = sma(price, 3);
    const auto population = rollingStd(price, 4);
    const auto sample = rollingStd(price, 4, 1);
    for (const auto& expression : std::array{previous, mean, population, sample}) {
        const auto& node = std::get<TimeSeriesNode>(builder.graph().node(expression.nodeId()));
        ASSERT_EQ(node.inputs.size(), 1u);
        EXPECT_EQ(node.inputs[0], price.nodeId());
    }
    EXPECT_EQ(std::get<LagConfig>(std::get<TimeSeriesNode>(builder.graph().node(previous.nodeId())).config).periods, 1u);
    EXPECT_EQ(std::get<SMAConfig>(std::get<TimeSeriesNode>(builder.graph().node(mean.nodeId())).config).window, 3u);
    EXPECT_EQ(std::get<RollingStdConfig>(std::get<TimeSeriesNode>(builder.graph().node(population.nodeId())).config).ddof, 0u);
    EXPECT_EQ(std::get<RollingStdConfig>(std::get<TimeSeriesNode>(builder.graph().node(sample.nodeId())).config).ddof, 1u);
    const auto plan = seriesPlan(builder.graph(), sample.nodeId());
    EXPECT_TRUE(std::holds_alternative<CompiledLagNode>(plan->nodes()[previous.nodeId().value()]));
    EXPECT_TRUE(std::holds_alternative<CompiledSMANode>(plan->nodes()[mean.nodeId().value()]));
    EXPECT_EQ(plan->stateLayout().rolling_std_states.size(), 2u);
    EXPECT_EQ(plan->outputRequiredHistory(), 3u);
}

TEST(TimeSeriesDSLTest, InvalidConfigurationsLeaveGraphUnchangedIncludingCompositeReturns) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto before = builder.graph().size();
    EXPECT_THROW((void)lag(price, 0), std::invalid_argument);
    EXPECT_THROW((void)sma(price, 0), std::invalid_argument);
    EXPECT_THROW((void)rollingStd(price, 0), std::invalid_argument);
    EXPECT_THROW((void)rollingStd(price, 3, 3), std::invalid_argument);
    EXPECT_THROW((void)returns(price, 0), std::invalid_argument);
    EXPECT_EQ(builder.graph().size(), before);
}

TEST(TimeSeriesDSLTest, ReturnsComposesExistingNodesAndRetainsRequestedPeriod) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto result = returns(price, 2);
    const auto& subtract = std::get<SubtractNode>(builder.graph().node(result.nodeId()));
    EXPECT_EQ(std::get<ConstantNode>(builder.graph().node(subtract.right)).value, ScalarValue{1.0});
    const auto& divide = std::get<DivideNode>(builder.graph().node(subtract.left));
    EXPECT_EQ(divide.left, price.nodeId());
    const auto& history = std::get<TimeSeriesNode>(builder.graph().node(divide.right));
    EXPECT_EQ(history.inputs[0], price.nodeId());
    EXPECT_EQ(std::get<LagConfig>(history.config).periods, 2u);
    EXPECT_EQ(builder.graph().size(), 5u);
    const auto plan = seriesPlan(builder.graph(), result.nodeId());
    GraphRuntimeState runtime{plan};
    const auto market = seriesData({100, 110, 125});
    for (std::size_t i = 0; i < 3; ++i) {
        const auto values = GraphEvaluator{}.evaluate(StrategyContext{market, i}, runtime);
        EXPECT_EQ(runtime.isValid(result.nodeId()), i == 2);
        if (i == 2) EXPECT_DOUBLE_EQ(std::get<double>(values[result.nodeId().value()]), 0.25);
    }
}

TEST(TimeSeriesDSLTest, NestedOperationsMatchManualGraphAndIndependentNumericalReference) {
    const std::vector<double> prices{100, 102, 104, 108, 110, 110};
    const auto market = seriesData(prices);
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto previous = lag(price, 2);
    const auto daily = returns(price);
    const auto mean_return = sma(daily, 2);
    const auto volatility = rollingStd(price, 3, 1);
    const auto plan = seriesPlan(builder.graph(), mean_return.nodeId());

    StrategyGraph manual;
    const auto input = manual.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto past = manual.lag(input, 2);
    const auto one_bar = manual.lag(input);
    const auto ratio = manual.add(DivideNode{input, one_bar});
    const auto one = manual.add(ConstantNode{1.0});
    const auto change = manual.add(SubtractNode{ratio, one});
    const auto mean = manual.sma(change, 2);
    const auto stddev = manual.rollingStd(input, 3, 1);
    const auto manual_plan = seriesPlan(manual, mean);
    const std::array dsl_nodes{previous.nodeId(), daily.nodeId(), mean_return.nodeId(), volatility.nodeId()};
    const std::array manual_nodes{past, change, mean, stddev};
    GraphRuntimeState runtime{plan}, reference{manual_plan};
    const GraphEvaluator evaluator;
    EXPECT_EQ(plan->outputRequiredHistory(), 2u);
    for (std::size_t i = 0; i < prices.size(); ++i) {
        (void)evaluator.evaluate(StrategyContext{market, i}, runtime);
        (void)evaluator.evaluate(StrategyContext{market, i}, reference);
        for (std::size_t j = 0; j < dsl_nodes.size(); ++j) {
            EXPECT_EQ(runtime.isValid(dsl_nodes[j]), reference.isValid(manual_nodes[j]));
            if (runtime.isValid(dsl_nodes[j])) EXPECT_EQ(runtime.values()[dsl_nodes[j].value()], reference.values()[manual_nodes[j].value()]);
        }
        EXPECT_EQ(runtime.isValid(mean_return.nodeId()), i >= 2);
        if (i >= 2) {
            const double expected = ((prices[i] / prices[i - 1] - 1.0) +
                                     (prices[i - 1] / prices[i - 2] - 1.0)) / 2.0;
            EXPECT_DOUBLE_EQ(std::get<double>(runtime.values()[mean_return.nodeId().value()]), expected);
            EXPECT_DOUBLE_EQ(std::get<double>(runtime.values()[previous.nodeId().value()]), prices[i - 2]);
            const double center = (prices[i] + prices[i - 1] + prices[i - 2]) / 3.0;
            double squared = 0;
            for (std::size_t j = i - 2; j <= i; ++j) squared += (prices[j] - center) * (prices[j] - center);
            EXPECT_NEAR(std::get<double>(runtime.values()[volatility.nodeId().value()]), std::sqrt(squared / 2.0), 1e-12);
        }
    }
}

TEST(TimeSeriesDSLTest, ExpressionsKeepOwnershipAfterBuilderDestruction) {
    const auto expressions = [] {
        GraphBuilder builder;
        const auto price = builder.close(InstrumentId{"AAPL"});
        return std::pair{price, sma(price, 3)};
    }();
    EXPECT_NO_THROW((void)lag(expressions.first));
    EXPECT_NO_THROW((void)rollingStd(expressions.second, 2));
    EXPECT_NO_THROW((void)sma(returns(expressions.first), 20));
    EXPECT_NO_THROW((void)(expressions.first - expressions.second));
}

TEST(TimeSeriesDSLTest, InvalidInputTypesRemainCompilerErrors) {
    for (int operation = 0; operation < 4; ++operation) {
        GraphBuilder builder;
        const auto flag = builder.constant(true);
        const auto expression = operation == 0 ? lag(flag) : operation == 1 ? sma(flag, 2)
            : operation == 2 ? rollingStd(flag, 2) : returns(flag);
        EXPECT_THROW((void)seriesPlan(builder.graph(), expression.nodeId()), std::invalid_argument);
    }
}

TEST(TimeSeriesDSLTest, WarmupHoldsAndAValidZeroReturnEmitsFlatten) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto target = sma(returns(price), 2);
    const auto plan = seriesPlan(builder.graph(), target.nodeId());
    GraphStrategy strategy{plan};
    const auto market = seriesData({100, 100, 100, 100});
    EXPECT_FALSE(strategy.onBar(StrategyContext{market, 0}));
    EXPECT_FALSE(strategy.onBar(StrategyContext{market, 1}));
    const auto decision = strategy.onBar(StrategyContext{market, 2});
    ASSERT_TRUE(decision);
    const auto& weights = std::get<TargetWeights>(*decision);
    ASSERT_EQ(weights.size(), 1u);
    EXPECT_DOUBLE_EQ(weights[0], 0.0);
    EXPECT_FALSE(strategy.onBar(StrategyContext{market, 3}));
}

TEST(TimeSeriesDSLTest, HistoricalZeroDivisorKeepsExceptionAndFailedRuntimeContract) {
    GraphBuilder builder;
    const auto result = returns(builder.close(InstrumentId{"AAPL"}) - 100.0);
    const auto plan = seriesPlan(builder.graph(), result.nodeId());
    GraphRuntimeState runtime{plan};
    const auto market = seriesData({100, 102});
    const GraphEvaluator evaluator;
    EXPECT_NO_THROW((void)evaluator.evaluate(StrategyContext{market, 0}, runtime));
    EXPECT_FALSE(runtime.isValid(result.nodeId()));
    EXPECT_THROW((void)evaluator.evaluate(StrategyContext{market, 1}, runtime), std::domain_error);
    EXPECT_TRUE(runtime.failed());
    EXPECT_FALSE(runtime.isValid(result.nodeId()));
    EXPECT_THROW((void)evaluator.evaluate(StrategyContext{market, 1}, runtime), std::logic_error);
}

TEST(TimeSeriesDSLTest, UnavailableInputsOccupyBarsUntilTheyLeaveTheRollingWindow) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto input = where(price > 102.0, price, lag(price, 2));
    const auto target = sma(input, 2);
    const auto plan = seriesPlan(builder.graph(), target.nodeId());
    const auto market = seriesData({100, 102, 104, 106, 108});
    GraphRuntimeState runtime{plan};
    for (std::size_t i = 0; i < market.numDates(); ++i) {
        (void)GraphEvaluator{}.evaluate(StrategyContext{market, i}, runtime);
        EXPECT_EQ(runtime.isValid(input.nodeId()), i >= 2);
        EXPECT_EQ(runtime.isValid(target.nodeId()), i >= 3);
        if (i >= 3) EXPECT_DOUBLE_EQ(std::get<double>(runtime.values()[target.nodeId().value()]),
                                   i == 3 ? 105.0 : 107.0);
    }
}
