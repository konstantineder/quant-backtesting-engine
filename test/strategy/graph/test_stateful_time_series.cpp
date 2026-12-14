#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph/strategy_graph.hpp"
#include "strategy/graph_strategy.hpp"
#include "strategy/sma_crossover_strategy.hpp"
#include "backtesting/backtest_engine.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
HistoricalMarketData seriesData(const std::vector<double>& samples,const std::vector<double>& prices={}) {
    const auto rows=static_cast<Eigen::Index>(samples.size());
    OHLCVData bars;
    bars.open=MarketMatrix(rows,1);bars.close=bars.open;bars.high=bars.open;bars.low=bars.open;bars.volume=bars.open;
    std::vector<Date> dates;
    const Date start=std::chrono::sys_days{std::chrono::year{2024}/1/1};
    for(Eigen::Index i=0;i<rows;++i) {
        dates.push_back(start+std::chrono::days{i});
        const double close=prices.empty()?101.0+i:prices[i];
        bars.close(i,0)=close;bars.open(i,0)=close-1;bars.high(i,0)=close+1;bars.low(i,0)=close-2;bars.volume(i,0)=samples[i];
    }
    return HistoricalMarketData{dates,{"AAPL"},bars};
}
std::shared_ptr<const CompiledStrategyGraph> seriesPlan(StrategyGraph graph,std::optional<NodeId> target={},
    std::optional<NodeId> guard={},TargetKind kind=TargetKind::WEIGHTS) {
    InstrumentRegistry registry;registry.registerInstrument(Equity{"AAPL","AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}},registry};
    const auto output=target?*target:graph.add(ConstantNode{1.0});
    graph.setOutputDefinition({kind,{{InstrumentId{"AAPL"},output}},guard,EmissionMode::ON_CHANGE});
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph,universe));
}
NodeId source(StrategyGraph& graph) {return graph.add(MarketDataNode{InstrumentId{"AAPL"},MarketDataField::VOLUME});}
}

TEST(TimeSeriesGraphTest, BuilderValidatesReferencesAndConfigurationWithoutMutation) {
    StrategyGraph graph;
    const auto input=graph.add(ConstantNode{1.0});
    EXPECT_THROW((void)graph.add(LagNode{input,0}),std::invalid_argument);
    EXPECT_THROW((void)graph.add(SMANode{input,0}),std::invalid_argument);
    EXPECT_THROW((void)graph.lag(NodeId{1},1),std::out_of_range);
    EXPECT_THROW((void)graph.lag(input,0),std::invalid_argument);
    EXPECT_THROW((void)graph.sma(input,0),std::invalid_argument);
    EXPECT_THROW((void)graph.rollingStd(input,2,2),std::invalid_argument);
    EXPECT_EQ(graph.size(),1u);
    EXPECT_EQ(graph.lag(input,1),NodeId{1});
}
TEST(TimeSeriesGraphTest, CompilerSpecializesNodesAndAssignsGlobalIndices) {
    StrategyGraph graph;const auto input=source(graph);
    const auto lag=graph.lag(input,2);const auto sma=graph.sma(lag,3);
    const auto stddev=graph.rollingStd(input,4,1);const auto lag2=graph.lag(stddev,1);
    const auto plan=seriesPlan(graph);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[lag.value()]).input,input);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[lag.value()]).state_index,0u);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[lag2.value()]).state_index,3u);
    EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[sma.value()]).state_index,1u);
    EXPECT_EQ(std::get<CompiledRollingStdNode>(plan->nodes()[stddev.value()]).state_index,2u);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[lag.value()]).periods,2u);
    EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[sma.value()]).window,3u);
    EXPECT_EQ(std::get<CompiledRollingStdNode>(plan->nodes()[stddev.value()]).ddof,1u);
    EXPECT_EQ(plan->stateCount(),4u);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[lag.value()]).createState().periods(),2u);
    EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[sma.value()]).createState().window(),3u);
    EXPECT_EQ(std::get<CompiledRollingStdNode>(plan->nodes()[stddev.value()]).createState().ddof(),1u);
    GraphRuntimeState runtime{plan};

}
TEST(TimeSeriesGraphTest, NumericInputsProduceDoubleAndBooleanInputsAreRejected) {
    for(int operation=0;operation<3;++operation) {
        for(bool boolean:{false,true}) {
            StrategyGraph graph;const auto input=graph.add(ConstantNode{boolean?ScalarValue{true}:ScalarValue{std::int64_t{7}}});
            const auto node=operation==0?graph.lag(input,1):operation==1?graph.sma(input,1):graph.rollingStd(input,1);
            if(boolean) EXPECT_THROW((void)seriesPlan(graph),std::invalid_argument);
            else EXPECT_EQ(seriesPlan(graph)->types()[node.value()],ScalarType::DOUBLE);
        }
    }
}
TEST(GraphValidityTest, TypedZeroIsNotInitiallyValidAndObservationHelpersCheckTypes) {
    StrategyGraph graph;const auto number=graph.add(ConstantNode{0.0});const auto flag=graph.add(ConstantNode{true});
    const auto plan=seriesPlan(graph);GraphRuntimeState runtime{plan};
    EXPECT_FALSE(runtime.isValid(number));EXPECT_FALSE(readObservation(number,runtime));
    writeObservation(number,0.0,runtime);EXPECT_TRUE(runtime.isValid(number));EXPECT_EQ(readObservation(number,runtime),Observation{0});
    writeObservation(number,std::nullopt,runtime);EXPECT_FALSE(runtime.isValid(number));
    EXPECT_THROW(writeObservation(number,std::numeric_limits<double>::infinity(),runtime),std::domain_error);
    EXPECT_THROW(writeObservation(flag,1.0,runtime),std::invalid_argument);
    EXPECT_THROW((void)runtime.isValid(NodeId{999}),std::out_of_range);
}
TEST(GraphValidityTest, MissingLagInputOccupiesAFullBarAndCanReturnValidPastValue) {
    const auto data=seriesData({0,1,1,0,1});
    StrategyGraph graph;const auto input=source(graph);const auto zero=graph.add(ConstantNode{0.0});
    const auto condition=graph.add(CompareNode{ComparisonOperator::GREATER,input,zero});
    const auto longlag=graph.lag(input,2);
    const auto intermittent=graph.add(WhereNode{condition,longlag,zero});
    const auto lag=graph.lag(intermittent,1);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    const std::vector<bool> expected{false,true,false,true,true};
    for(std::size_t i=0;i<data.numDates();++i) {
        (void)evaluator.evaluate(StrategyContext{data,i},runtime);
        EXPECT_EQ(runtime.isValid(lag),expected[i]);
        if(i==1) {EXPECT_FALSE(runtime.isValid(intermittent));EXPECT_TRUE(runtime.isValid(lag));}
    }
}
TEST(GraphValidityTest, WhereUsesOnlySelectedBranchAndStatelessOperationsWaitForInputs) {
    const auto data=seriesData({2,4,6});
    StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto one=graph.add(ConstantNode{1.0});const auto flag=graph.add(ConstantNode{false});
    const auto selected=graph.add(WhereNode{flag,lag,one});
    const auto waiting=graph.add(WhereNode{flag,one,lag});
    const auto divided=graph.add(DivideNode{one,lag});
    const auto compare=graph.add(CompareNode{ComparisonOperator::GREATER,lag,one});
    const auto logical=graph.add(AndNode{compare,flag});const auto inverse=graph.add(NotNode{compare});
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    (void)evaluator.evaluate(StrategyContext{data,0},runtime);
    EXPECT_TRUE(runtime.isValid(selected));
    for(auto node:{waiting,divided,compare,logical,inverse})EXPECT_FALSE(runtime.isValid(node));
    const auto values=evaluator.evaluate(StrategyContext{data,1},runtime);
    for(auto node:{selected,waiting,divided,compare,logical,inverse})EXPECT_TRUE(runtime.isValid(node));
    EXPECT_EQ(values[divided.value()],ScalarValue{0.5});
}
TEST(GraphValidityTest, UnselectedStatefulBranchUpdatesAndSharedNodesUpdateOnlyOnce) {
    const auto data=seriesData({2,4,6});
    StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto flag=graph.add(ConstantNode{false});const auto one=graph.add(ConstantNode{1.0});
    (void)graph.add(WhereNode{flag,lag,one});const auto twice=graph.add(AddNode{lag,lag});
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    (void)evaluator.evaluate(StrategyContext{data,0},runtime);
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,1},runtime)[twice.value()],ScalarValue{4.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,2},runtime)[twice.value()],ScalarValue{8.0});
}
TEST(StatefulEvaluationTest, LagSmaStdAndNestedOperationsMatchReferences) {
    const auto data=seriesData({2,4,6,8,10,12});
    StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto sma=graph.sma(input,2);const auto stddev=graph.rollingStd(input,2,0);
    const auto nested=graph.sma(lag,2);const auto nested2=graph.sma(sma,2);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    for(std::size_t i=0;i<data.numDates();++i) {
        const auto values=evaluator.evaluate(StrategyContext{data,i},runtime);
        EXPECT_EQ(runtime.isValid(lag),i>=1);EXPECT_EQ(runtime.isValid(sma),i>=1);EXPECT_EQ(runtime.isValid(stddev),i>=1);
        EXPECT_EQ(runtime.isValid(nested),i>=2);EXPECT_EQ(runtime.isValid(nested2),i>=2);
        if(i>=1) {EXPECT_EQ(values[lag.value()],ScalarValue{2.0*i});EXPECT_EQ(values[sma.value()],ScalarValue{2.0*i+1});EXPECT_EQ(values[stddev.value()],ScalarValue{1.0});}
        if(i>=2) {EXPECT_EQ(values[nested.value()],ScalarValue{2.0*i-1});EXPECT_EQ(values[nested2.value()],ScalarValue{2.0*i});}
    }
}
TEST(StatefulEvaluationTest, MissingWindowRecoversWhenObservationLeavesBuffer) {
    const auto data=seriesData({0,1,1,0,1,1});
    StrategyGraph graph;const auto input=source(graph);const auto zero=graph.add(ConstantNode{0.0});
    const auto cond=graph.add(CompareNode{ComparisonOperator::GREATER,input,zero});const auto delayed=graph.lag(input,2);
    const auto intermittent=graph.add(WhereNode{cond,delayed,zero});
    const auto sma=graph.sma(intermittent,2);const auto stddev=graph.rollingStd(intermittent,2);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    for(std::size_t i=0;i<data.numDates();++i) {
        (void)evaluator.evaluate(StrategyContext{data,i},runtime);
        EXPECT_EQ(runtime.isValid(sma),i>=3);EXPECT_EQ(runtime.isValid(stddev),i>=3);
    }
}
TEST(StatefulEvaluationTest, IndependentRuntimesHaveIndependentStartTimesAndBuffers) {
    const auto data=seriesData({2,4,6,8});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState first{plan},second{plan};
    (void)evaluator.evaluate(StrategyContext{data,0},first);(void)evaluator.evaluate(StrategyContext{data,2},second);
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,1},first)[lag.value()],ScalarValue{2.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,3},second)[lag.value()],ScalarValue{6.0});
    EXPECT_NE(first.values().data(),second.values().data());
}
TEST(StatefulEvaluationTest, ConsecutiveIndicesRequiredButRejectedCallsDoNotAdvanceState) {
    const auto data=seriesData({2,4,6,8,10});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    (void)evaluator.evaluate(StrategyContext{data,2},runtime);
    for(std::size_t i:{2u,0u,4u}) EXPECT_THROW((void)evaluator.evaluate(StrategyContext{data,i},runtime),std::invalid_argument);
    EXPECT_FALSE(runtime.failed());
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,3},runtime)[lag.value()],ScalarValue{6.0});
}
TEST(StatefulEvaluationTest, NumericalErrorsStillThrowAndFailedHistoryMustNotBeReused) {
    const auto data=seriesData({1,0,2});StrategyGraph graph;const auto input=source(graph);
    const auto lag=graph.lag(input,1);const auto one=graph.add(ConstantNode{1.0});(void)graph.add(DivideNode{one,input});
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    (void)evaluator.evaluate(StrategyContext{data,0},runtime);
    EXPECT_THROW((void)evaluator.evaluate(StrategyContext{data,1},runtime),std::domain_error);
    EXPECT_TRUE(runtime.failed());for(auto valid:runtime.validity())EXPECT_EQ(valid,0);
    EXPECT_THROW((void)evaluator.evaluate(StrategyContext{data,2},runtime),std::logic_error);
    GraphRuntimeState fresh{plan};(void)evaluator.evaluate(StrategyContext{data,2},fresh);EXPECT_FALSE(fresh.isValid(lag));
}
TEST(GraphHistoryTest, RequiredHistoryForReturnsStdAndSmaIsConservative) {
    StrategyGraph graph;const auto price=source(graph);const auto lag=graph.lag(price,1);
    const auto ratio=graph.add(DivideNode{price,lag});const auto one=graph.add(ConstantNode{1.0});
    const auto returns=graph.add(SubtractNode{ratio,one});const auto stddev=graph.rollingStd(returns,20);const auto sma=graph.sma(stddev,5);
    const auto plan=seriesPlan(graph,sma);
    EXPECT_EQ(plan->requiredHistory()[price.value()],0u);EXPECT_EQ(plan->requiredHistory()[lag.value()],1u);
    EXPECT_EQ(plan->requiredHistory()[returns.value()],1u);EXPECT_EQ(plan->requiredHistory()[stddev.value()],20u);
    EXPECT_EQ(plan->requiredHistory()[sma.value()],24u);EXPECT_EQ(plan->outputRequiredHistory(),24u);
}
TEST(GraphHistoryTest, ConditionalAndEmissionHistoryAndOverflow) {
    StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,3);const auto zero=graph.add(ConstantNode{0.0});
    const auto flag=graph.add(ConstantNode{false});const auto selected=graph.add(WhereNode{flag,lag,zero});
    const auto guard=graph.add(CompareNode{ComparisonOperator::GREATER,lag,zero});
    const auto plan=seriesPlan(graph,selected,guard);
    EXPECT_EQ(plan->requiredHistory()[selected.value()],3u);EXPECT_EQ(plan->outputRequiredHistory(),3u);
    StrategyGraph huge;const auto value=source(huge);const auto max=huge.lag(value,std::numeric_limits<std::size_t>::max());
    EXPECT_EQ(seriesPlan(huge)->requiredHistory()[max.value()],std::numeric_limits<std::size_t>::max());
    (void)huge.sma(max,2);EXPECT_THROW((void)seriesPlan(huge),std::overflow_error);
}
TEST(GraphOutputValidityTest, WarmupHoldsAndValidZeroExplicitlyFlattens) {
    const auto data=seriesData({0,2,3});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    GraphStrategy strategy{seriesPlan(graph,lag,{},TargetKind::QUANTITIES)};
    EXPECT_FALSE(strategy.onBar(StrategyContext{data,0}));const auto zero=strategy.onBar(StrategyContext{data,1});ASSERT_TRUE(zero);
    EXPECT_EQ(std::get<TargetQuantities>(*zero)[0],0.0);const auto two=strategy.onBar(StrategyContext{data,2});ASSERT_TRUE(two);
    EXPECT_EQ(std::get<TargetQuantities>(*two)[0],2.0);
}
TEST(GraphOutputValidityTest, SuppressedEmissionStillAdvancesHistories) {
    const auto data=seriesData({0,1,0,1});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto zero=graph.add(ConstantNode{0.0});const auto guard=graph.add(CompareNode{ComparisonOperator::GREATER,input,zero});
    GraphStrategy strategy{seriesPlan(graph,lag,guard,TargetKind::QUANTITIES)};
    EXPECT_FALSE(strategy.onBar(StrategyContext{data,0}));
    const auto first=strategy.onBar(StrategyContext{data,1});ASSERT_TRUE(first);EXPECT_EQ(std::get<TargetQuantities>(*first)[0],0);
    EXPECT_FALSE(strategy.onBar(StrategyContext{data,2}));
    EXPECT_FALSE(strategy.onBar(StrategyContext{data,3})); // Previous output 0, not previous input 1.
}
TEST(TimeSeriesIntegrationTest, HandCalculatedLagNextOpenCashAndEquity) {
    const auto data=seriesData({0,2,2,0,0});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    GraphStrategy strategy{seriesPlan(graph,lag,{},TargetKind::QUANTITIES)};
    InstrumentRegistry registry;registry.registerInstrument(Equity{"AAPL","AAPL"});
    const auto universe=InstrumentUniverse::fromInstrumentIds(data.instrumentIds(),registry);
    BacktestConfig config;config.initial_cash=1000;
    const auto result=BacktestEngine{config}.run(strategy,universe,data);
    ASSERT_EQ(result.fills().size(),1u);EXPECT_EQ(result.fills()[0].barIndex(),3u);EXPECT_DOUBLE_EQ(result.fills()[0].price(),103);
    const std::vector<double> expected{1000,1000,1000,1002,1004};
    for(std::size_t i=0;i<expected.size();++i)EXPECT_DOUBLE_EQ(result.equityCurve()[i],expected[i]);
    EXPECT_DOUBLE_EQ(result.finalValuation().cash,794);EXPECT_DOUBLE_EQ(result.finalValuation().position_market_value,210);
}
TEST(TimeSeriesIntegrationTest, SmaCrossoverMatchesNativeStrategyAndRepeatedRuns) {
    const std::vector<double> prices{110,109,108,107,109,112,114,111,108,106,109,113,116,115,111,107,105,108,112,115};
    const auto data=seriesData(std::vector<double>(prices.size(),1000),prices);
    StrategyGraph graph;const auto price=graph.add(MarketDataNode{InstrumentId{"AAPL"},MarketDataField::CLOSE});
    const auto fast=graph.sma(price,2),slow=graph.sma(price,4);
    const auto flag=graph.add(CompareNode{ComparisonOperator::GREATER,fast,slow});
    const auto one=graph.add(ConstantNode{1.0}),zero=graph.add(ConstantNode{0.0});const auto target=graph.add(WhereNode{flag,one,zero});
    const auto plan=seriesPlan(graph,target);GraphStrategy compiled{plan};SmaCrossoverStrategy native{0,2,4};
    for(std::size_t i=0;i<data.numDates();++i) {
        const auto a=compiled.onBar(StrategyContext{data,i}),b=native.onBar(StrategyContext{data,i});
        ASSERT_EQ(a.has_value(),b.has_value());if(a)EXPECT_EQ(std::get<TargetWeights>(*a)[0],std::get<TargetWeights>(*b)[0]);
    }
    InstrumentRegistry registry;registry.registerInstrument(Equity{"AAPL","AAPL"});const auto universe=InstrumentUniverse::fromInstrumentIds(data.instrumentIds(),registry);
    const BacktestEngine engine{BacktestConfig{}};
    GraphStrategy graph_run{plan};SmaCrossoverStrategy native_run{0,2,4};
    const auto a=engine.run(graph_run,universe,data),b=engine.run(native_run,universe,data);
    ASSERT_EQ(a.fills().size(),b.fills().size());ASSERT_GE(a.fills().size(),4u);
    for(std::size_t i=0;i<a.fills().size();++i){EXPECT_EQ(a.fills()[i].barIndex(),b.fills()[i].barIndex());EXPECT_DOUBLE_EQ(a.fills()[i].quantity(),b.fills()[i].quantity());}
    for(std::size_t i=0;i<a.numBars();++i)EXPECT_DOUBLE_EQ(a.equityCurve()[i],b.equityCurve()[i]);
    GraphStrategy fresh{plan};const auto repeated=engine.run(fresh,universe,data);
    for(std::size_t i=0;i<a.numBars();++i)EXPECT_DOUBLE_EQ(a.equityCurve()[i],repeated.equityCurve()[i]);
}

TEST(GraphValidityTest, StatelessFailureInvalidatesAllResultsAndCanRecover) {
    const auto data=seriesData({0,2});StrategyGraph graph;const auto input=source(graph);
    const auto one=graph.add(ConstantNode{1.0});const auto ratio=graph.add(DivideNode{one,input});
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    EXPECT_THROW((void)evaluator.evaluate(StrategyContext{data,0},runtime),std::domain_error);
    for(auto valid:runtime.validity())EXPECT_EQ(valid,0);
    EXPECT_FALSE(runtime.failed());
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data,1},runtime)[ratio.value()],ScalarValue{0.5});
    for(auto valid:runtime.validity())EXPECT_EQ(valid,1);
}
TEST(GraphOutputValidityTest, UnavailableEmissionConditionSuppressesAnOtherwiseValidZeroTarget) {
    const auto data=seriesData({1,1});StrategyGraph graph;const auto input=source(graph);const auto lag=graph.lag(input,1);
    const auto zero=graph.add(ConstantNode{0.0});const auto guard=graph.add(CompareNode{ComparisonOperator::GREATER,lag,zero});
    GraphStrategy strategy{seriesPlan(graph,zero,guard)};
    EXPECT_FALSE(strategy.onBar(StrategyContext{data,0}));const auto decision=strategy.onBar(StrategyContext{data,1});
    ASSERT_TRUE(decision);EXPECT_EQ(std::get<TargetWeights>(*decision)[0],0.0);
}
TEST(GraphOutputValidityTest, OneUnavailableTargetSuppressesTheEntireMultiInstrumentDecision) {
    InstrumentRegistry registry;registry.registerInstrument(Equity{"AAPL","AAPL"});registry.registerInstrument(Equity{"MSFT","MSFT"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"},InstrumentId{"MSFT"}},registry};
    OHLCVData bars;bars.open=MarketMatrix::Constant(3,2,100);bars.close=bars.open;bars.high=bars.open;bars.low=bars.open;
    bars.volume=MarketMatrix::Constant(3,2,1);
    const Date start=std::chrono::sys_days{std::chrono::year{2024}/1/1};
    const HistoricalMarketData data{{start,start+std::chrono::days{1},start+std::chrono::days{2}},{"AAPL","MSFT"},bars};
    StrategyGraph graph;const auto one=graph.add(ConstantNode{1.0});const auto lag=graph.lag(one,2);
    graph.setOutputDefinition({TargetKind::WEIGHTS,{{InstrumentId{"MSFT"},one},{InstrumentId{"AAPL"},lag}},std::nullopt});
    auto plan=std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph,universe));
    GraphStrategy strategy{plan};EXPECT_FALSE(strategy.onBar(StrategyContext{data,0}));EXPECT_FALSE(strategy.onBar(StrategyContext{data,1}));
    const auto decision=strategy.onBar(StrategyContext{data,2});ASSERT_TRUE(decision);
    EXPECT_EQ(std::get<TargetWeights>(*decision)[0],1.0);EXPECT_EQ(std::get<TargetWeights>(*decision)[1],1.0);
}
TEST(StatefulEvaluationTest, RollingStdOfReturnsAndIntegerLagHaveDoubleOutputs) {
    const auto data=seriesData({1,1,1,1});StrategyGraph graph;
    const auto close=graph.add(MarketDataNode{InstrumentId{"AAPL"},MarketDataField::CLOSE});const auto past=graph.lag(close,1);
    const auto ratio=graph.add(DivideNode{close,past});const auto one=graph.add(ConstantNode{1.0});
    const auto returns=graph.add(SubtractNode{ratio,one});const auto stddev=graph.rollingStd(returns,2);
    const auto integer=graph.add(ConstantNode{std::int64_t{7}});const auto integer_lag=graph.lag(integer,1);
    const auto plan=seriesPlan(graph);const GraphEvaluator evaluator{};GraphRuntimeState runtime{plan};
    (void)evaluator.evaluate(StrategyContext{data,0},runtime);(void)evaluator.evaluate(StrategyContext{data,1},runtime);
    EXPECT_FALSE(runtime.isValid(stddev));
    const auto values=evaluator.evaluate(StrategyContext{data,2},runtime);
    EXPECT_TRUE(runtime.isValid(stddev));
    EXPECT_NEAR(std::get<double>(values[stddev.value()]),std::abs(103.0/102-102.0/101)/2,1e-14);
    EXPECT_EQ(values[integer_lag.value()],ScalarValue{7.0});
}

TEST(TimeSeriesIntegrationTest, ZeroVarianceIsValidZeroAndProtectedZScoreCanHoldWithoutChangingExceptions) {
    const auto data=seriesData({1,1,1},{100,100,100});
    for(bool protect:{false,true}) {
        StrategyGraph graph;const auto price=graph.add(MarketDataNode{InstrumentId{"AAPL"},MarketDataField::CLOSE});
        const auto mean=graph.sma(price,2),stddev=graph.rollingStd(price,2);
        const auto zero=graph.add(ConstantNode{0.0}),one=graph.add(ConstantNode{1.0});
        const auto positive=graph.add(CompareNode{ComparisonOperator::GREATER,stddev,zero});
        const auto denominator=protect?graph.add(WhereNode{positive,stddev,one}):stddev;
        const auto centered=graph.add(SubtractNode{price,mean});const auto z=graph.add(DivideNode{centered,denominator});
        const auto plan=seriesPlan(graph,z,positive);GraphStrategy strategy{plan};
        EXPECT_FALSE(strategy.onBar(StrategyContext{data,0}));
        if(protect) EXPECT_FALSE(strategy.onBar(StrategyContext{data,1}));
        else EXPECT_THROW((void)strategy.onBar(StrategyContext{data,1}),std::domain_error);
    }
}

TEST(TimeSeriesStateArchitectureTest, StatelessAndSingleStateGraphsHaveAccurateCounts) {
    StrategyGraph stateless;
    const auto constant = stateless.add(ConstantNode{2.0});
    const auto plain = seriesPlan(stateless, constant);
    EXPECT_EQ(plain->stateCount(), 0u);
    GraphRuntimeState runtime(plain);
    const auto data = seriesData({1, 2});
    const GraphEvaluator evaluator;
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 0}, runtime)[constant.value()], ScalarValue{2.0});
    // Stateless runtimes do not impose the stateful consecutive-bar contract.
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 0}, runtime)[constant.value()], ScalarValue{2.0});

    StrategyGraph graph;
    const auto input = source(graph);
    const auto mean = graph.sma(input, 2);
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto plan = seriesPlan(graph, mean);
        EXPECT_EQ(plan->stateCount(), 1u);
        EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[mean.value()]).state_index, 0u);
    }
}

TEST(TimeSeriesStateArchitectureTest, InterleavedAndSameTypeNodesHaveIndependentStates) {
    StrategyGraph graph;
    const auto input = source(graph);
    const auto fast = graph.sma(input, 2);
    const auto constant = graph.add(ConstantNode{1.0});
    (void)graph.add(AddNode{input, constant});
    const auto slow = graph.sma(input, 3);
    const auto past = graph.lag(slow, 1);
    const auto plan = seriesPlan(graph, past);
    ASSERT_EQ(plan->stateCount(), 3u);
    EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[fast.value()]).state_index, 0u);
    EXPECT_EQ(std::get<CompiledSMANode>(plan->nodes()[slow.value()]).state_index, 1u);
    EXPECT_EQ(std::get<CompiledLagNode>(plan->nodes()[past.value()]).state_index, 2u);
    GraphRuntimeState runtime(plan);
    const auto data = seriesData({2, 4, 6, 8});
    const GraphEvaluator evaluator;
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        const auto values = evaluator.evaluate(StrategyContext{data, bar}, runtime);
        EXPECT_EQ(runtime.isValid(fast), bar >= 1);
        EXPECT_EQ(runtime.isValid(slow), bar >= 2);
        EXPECT_EQ(runtime.isValid(past), bar >= 3);
        if (bar == 3) {
            EXPECT_EQ(values[fast.value()], ScalarValue{7.0});
            EXPECT_EQ(values[slow.value()], ScalarValue{6.0});
            EXPECT_EQ(values[past.value()], ScalarValue{4.0});
        }
    }
}

TEST(TimeSeriesStateArchitectureTest, RuntimeCopiesAndFreshInstancesOwnTheirHistories) {
    StrategyGraph graph;
    const auto mean = graph.sma(source(graph), 2);
    const auto plan = seriesPlan(graph, mean);
    const auto data = seriesData({2, 4, 8, 16});
    const auto other = seriesData({2, 4, 20, 24});
    const GraphEvaluator evaluator;
    GraphRuntimeState first(plan);
    (void)evaluator.evaluate(StrategyContext{data, 0}, first);
    (void)evaluator.evaluate(StrategyContext{data, 1}, first);
    auto copied = first;
    GraphRuntimeState fresh(plan);
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 2}, first)[mean.value()], ScalarValue{6.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{other, 2}, copied)[mean.value()], ScalarValue{12.0});
    (void)evaluator.evaluate(StrategyContext{other, 0}, fresh);
    EXPECT_FALSE(fresh.isValid(mean));
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 3}, first)[mean.value()], ScalarValue{12.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{other, 3}, copied)[mean.value()], ScalarValue{22.0});
}

TEST(TimeSeriesStateArchitectureTest, ParallelBacktestsCanShareOneImmutablePlan) {
    StrategyGraph graph;
    const auto input = source(graph);
    const auto mean = graph.sma(input, 2);
    const auto target = graph.lag(mean, 1);
    const auto plan = seriesPlan(graph, target, {}, TargetKind::QUANTITIES);
    const auto data = seriesData({2, 4, 6, 8, 10, 12});
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    const BacktestEngine engine(BacktestConfig{});
    const auto run = [&] {
        GraphStrategy strategy(plan);
        return engine.run(strategy, universe, data);
    };
    const auto reference = run();
    auto first = std::async(std::launch::async, run);
    auto second = std::async(std::launch::async, run);
    for (auto* job : {&first, &second}) {
        const auto result = job->get();
        EXPECT_EQ(std::vector<double>(result.equityCurve().begin(), result.equityCurve().end()),
                  std::vector<double>(reference.equityCurve().begin(), reference.equityCurve().end()));
        ASSERT_EQ(result.fills().size(), reference.fills().size());
        for (std::size_t i = 0; i < result.fills().size(); ++i) {
            EXPECT_EQ(result.fills()[i].quantity(), reference.fills()[i].quantity());
            EXPECT_EQ(result.fills()[i].price(), reference.fills()[i].price());
        }
        EXPECT_EQ(result.finalValuation().net_pnl, reference.finalValuation().net_pnl);
    }
}

TEST(EMAGraphTest, CompilesGlobalStateIndicesAndEvaluatesNestedWarmup) {
    StrategyGraph graph;
    const auto input = source(graph);
    const auto past = graph.lag(input, 1);
    const auto ema = graph.add(EMANode{past, 3, .25});
    const auto smoothed = graph.sma(ema, 2);
    const auto plan = seriesPlan(graph, smoothed);
    ASSERT_EQ(plan->stateCount(), 3u);
    const auto& compiled = std::get<CompiledEMANode>(plan->nodes()[ema.value()]);
    EXPECT_EQ(compiled.state_index, 1u);
    EXPECT_EQ(compiled.period, 3u);
    EXPECT_EQ(compiled.smoothing_factor, .25);
    EXPECT_EQ(plan->requiredHistory()[ema.value()], 3u);
    EXPECT_EQ(plan->outputRequiredHistory(), 4u);
    const auto data = seriesData({10, 20, 30, 40, 50, 60});
    GraphRuntimeState runtime(plan);
    const GraphEvaluator evaluator;
    const std::vector<Observation> expected{std::nullopt, std::nullopt, std::nullopt, 20, 25, 31.25};
    for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
        const auto values = evaluator.evaluate(StrategyContext{data, bar}, runtime);
        EXPECT_EQ(runtime.isValid(ema), expected[bar].has_value());
        if (expected[bar]) EXPECT_EQ(values[ema.value()], ScalarValue{*expected[bar]});
        EXPECT_EQ(runtime.isValid(smoothed), bar >= 4);
        if (bar == 4) EXPECT_EQ(values[smoothed.value()], ScalarValue{22.5});
        if (bar == 5) EXPECT_EQ(values[smoothed.value()], ScalarValue{28.125});
    }
}

TEST(EMAGraphTest, MultipleEmaStatesAndRuntimeCopiesRemainIndependent) {
    StrategyGraph graph;
    const auto input = source(graph);
    const auto slow = graph.add(EMANode{input, 3, .25});
    const auto fast = graph.add(EMANode{input, 3, .75});
    const auto plan = seriesPlan(graph, slow);
    const auto data = seriesData({10, 20, 30, 40});
    const auto alternative = seriesData({10, 20, 30, 60});
    GraphRuntimeState runtime(plan);
    const GraphEvaluator evaluator;
    for (std::size_t bar = 0; bar < 3; ++bar)
        (void)evaluator.evaluate(StrategyContext{data, bar}, runtime);
    auto copied = runtime;
    const auto values = evaluator.evaluate(StrategyContext{data, 3}, runtime);
    EXPECT_EQ(values[slow.value()], ScalarValue{25.0});
    EXPECT_EQ(values[fast.value()], ScalarValue{35.0});
    const auto branch = evaluator.evaluate(StrategyContext{alternative, 3}, copied);
    EXPECT_EQ(branch[slow.value()], ScalarValue{30.0});
    EXPECT_EQ(branch[fast.value()], ScalarValue{50.0});
    EXPECT_EQ(runtime.values()[slow.value()], ScalarValue{25.0});
}

TEST(EMAGraphTest, RejectsInvalidConfigurationTypesAndHistoryOverflow) {
    StrategyGraph graph;
    const auto input = source(graph);
    EXPECT_THROW((void)graph.add(EMANode{input, 0, .5}), std::invalid_argument);
    for (double alpha : {0., -1., 1.1, std::numeric_limits<double>::quiet_NaN(),
                          std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)graph.add(EMANode{input, 3, alpha}), std::invalid_argument);
        EXPECT_EQ(graph.size(), 1u);
    }
    const auto flag = graph.add(ConstantNode{true});
    const auto invalid = graph.add(EMANode{flag, 3, .5});
    EXPECT_THROW((void)seriesPlan(graph, invalid), std::invalid_argument);

    StrategyGraph overflowing;
    const auto past = overflowing.lag(source(overflowing), std::numeric_limits<std::size_t>::max());
    const auto ema = overflowing.add(EMANode{past, 2, .5});
    EXPECT_THROW((void)seriesPlan(overflowing, ema), std::overflow_error);
}
