#include "strategy/graph/graph_runtime_state.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(std::is_same_v<decltype(std::declval<GraphRuntimeState&>().parameters()),
                             const ParameterSet&>);
static_assert(std::is_same_v<decltype(std::declval<GraphRuntimeState&>().values()),
                             std::span<const ScalarValue>>);

namespace {

std::shared_ptr<const CompiledStrategyGraph> runtimePlan() {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}}, registry};
    StrategyGraph graph;
    (void)graph.add(ConstantNode{5.5});
    (void)graph.add(ConstantNode{std::int64_t{7}});
    (void)graph.add(ConstantNode{true});
    const auto real = graph.addParameter({"scale", 0.5});
    const auto integer = graph.addParameter({"window", std::int64_t{20}});
    const auto boolean = graph.addParameter({"enabled", true});
    const auto scale = graph.add(ParameterNode{real});
    (void)graph.add(ParameterNode{integer});
    (void)graph.add(ParameterNode{boolean});
    const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto output = graph.add(AddNode{price, scale});
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, output}}, std::nullopt});
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}

HistoricalMarketData runtimeData() {
    OHLCVData bars;
    bars.close = MarketMatrix(2, 1);
    bars.close << 100.0, 110.0;
    bars.open = bars.close;
    bars.high = bars.close;
    bars.low = bars.close;
    bars.volume = MarketMatrix::Constant(2, 1, 1000.0);
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    return HistoricalMarketData{{start, start + std::chrono::days{1}}, {"AAPL"}, bars};
}

} // namespace

TEST(GraphRuntimeStateTest, RejectsNullPlanBeforeDereference) {
    EXPECT_THROW((void)GraphRuntimeState{nullptr}, std::invalid_argument);
}

TEST(GraphRuntimeStateTest, InitializesTypedValueBuffer) {
    const auto plan = runtimePlan();
    const GraphRuntimeState runtime{plan};
    const std::array<ScalarValue, 8> expected{
        0.0, std::int64_t{0}, false, 0.0, std::int64_t{0}, false, 0.0, 0.0};
    ASSERT_EQ(runtime.values().size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(runtime.values()[i], expected[i]);
        EXPECT_EQ(scalarTypeOf(runtime.values()[i]), plan->types()[i]);
    }
}

TEST(GraphRuntimeStateTest, InitializesDefaultsAndIndependentParameterBindings) {
    const auto plan = runtimePlan();
    const GraphRuntimeState defaults{plan};
    const std::array overrides{ParameterOverride{"enabled", false},
        ParameterOverride{"scale", 2.0}, ParameterOverride{"window", std::int64_t{50}}};
    const GraphRuntimeState custom{plan, overrides};
    EXPECT_EQ(defaults.parameters().value(ParameterId{0}), ScalarValue{0.5});
    EXPECT_EQ(defaults.parameters().value(ParameterId{1}), ScalarValue{std::int64_t{20}});
    EXPECT_EQ(defaults.parameters().value(ParameterId{2}), ScalarValue{true});
    EXPECT_EQ(custom.parameters().value(ParameterId{0}), ScalarValue{2.0});
    EXPECT_EQ(custom.parameters().value(ParameterId{1}), ScalarValue{std::int64_t{50}});
    EXPECT_EQ(custom.parameters().value(ParameterId{2}), ScalarValue{false});
    const std::array wrong_type{ParameterOverride{"window", 50.0}};
    EXPECT_THROW((void)(GraphRuntimeState{plan, wrong_type}), std::invalid_argument);
    EXPECT_EQ(plan->parameters()[1].default_value, ScalarValue{std::int64_t{20}});
}

TEST(GraphRuntimeStateTest, OneConstEvaluatorUsesIndependentRuntimesAndReusesTheirBuffers) {
    const auto data = runtimeData();
    const auto plan = runtimePlan();
    const GraphEvaluator evaluator{};
    GraphRuntimeState first{plan};
    const std::array overrides{ParameterOverride{"scale", 2.0}};
    GraphRuntimeState second{plan, overrides};
    const auto* first_storage = first.values().data();
    const auto* second_storage = second.values().data();
    EXPECT_NE(first_storage, second_storage);
    EXPECT_NE(first.parameters().values().data(), second.parameters().values().data());
    const auto a = evaluator.evaluate(StrategyContext{data, 0}, first);
    const auto b = evaluator.evaluate(StrategyContext{data, 0}, second);
    EXPECT_EQ(a.data(), first_storage);
    EXPECT_EQ(b.data(), second_storage);
    EXPECT_EQ(a[7], ScalarValue{100.5});
    EXPECT_EQ(b[7], ScalarValue{102.0});
    (void)evaluator.evaluate(StrategyContext{data, 1}, second);
    EXPECT_EQ(a[7], ScalarValue{100.5});
    EXPECT_EQ(b[7], ScalarValue{112.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 1}, first).data(), first_storage);
    EXPECT_EQ(a[7], ScalarValue{110.5});
}

TEST(GraphRuntimeStateTest, FreshRuntimeStartsAnIndependentRunOnTheSameEvaluator) {
    const auto data = runtimeData();
    const auto plan = runtimePlan();
    const GraphEvaluator evaluator{};
    GraphRuntimeState first{plan};
    const auto initial = evaluator.evaluate(StrategyContext{data, 0}, first);
    const std::vector<ScalarValue> expected{initial.begin(), initial.end()};
    (void)evaluator.evaluate(StrategyContext{data, 1}, first);
    GraphRuntimeState fresh{plan};
    EXPECT_EQ(fresh.values()[7], ScalarValue{0.0});
    const auto repeated = evaluator.evaluate(StrategyContext{data, 0}, fresh);
    EXPECT_EQ(std::vector(repeated.begin(), repeated.end()), expected);
}

TEST(GraphRuntimeStateTest, OneEvaluatorAlternatesBetweenDifferentPlans) {
    const auto data = runtimeData();
    const auto plan = runtimePlan();
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}}, registry};
    StrategyGraph graph;
    const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto lag = graph.lag(price, 1);
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, lag}}, std::nullopt});
    const auto other_plan = std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
    const GraphEvaluator evaluator{};
    GraphRuntimeState first{plan};
    GraphRuntimeState second{other_plan};
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 0}, first)[7], ScalarValue{100.5});
    (void)evaluator.evaluate(StrategyContext{data, 0}, second);
    EXPECT_FALSE(second.isValid(lag));
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 1}, first)[7], ScalarValue{110.5});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 1}, second)[lag.value()], ScalarValue{100.0});
    EXPECT_TRUE(second.isValid(lag));
    EXPECT_EQ(first.values()[7], ScalarValue{110.5});
}

TEST(GraphRuntimeStateTest, CopiesOwnIndependentValuesAndShareOnlyTheImmutablePlan) {
    const auto data = runtimeData();
    const auto plan = runtimePlan();
    const GraphEvaluator evaluator{};
    GraphRuntimeState original{plan};
    (void)evaluator.evaluate(StrategyContext{data, 0}, original);
    auto copy = original;
    EXPECT_NE(copy.values().data(), original.values().data());
    EXPECT_NE(copy.parameters().values().data(), original.parameters().values().data());
    (void)evaluator.evaluate(StrategyContext{data, 1}, copy);
    EXPECT_EQ(original.values()[7], ScalarValue{100.5});
    EXPECT_EQ(copy.values()[7], ScalarValue{110.5});
}

TEST(GraphRuntimeStateTest, OwnsPlanLifetimeAndCopiesCallerOverrides) {
    const auto data = runtimeData();
    auto plan = runtimePlan();
    std::weak_ptr<const CompiledStrategyGraph> lifetime = plan;
    const GraphEvaluator evaluator{};
    std::vector<ParameterOverride> overrides{{"scale", 2.0}};
    GraphRuntimeState runtime{plan, overrides};
    overrides[0].value = 99.0;
    overrides.clear();
    plan.reset();
    EXPECT_FALSE(lifetime.expired());
    EXPECT_EQ(runtime.parameters().value(ParameterId{0}), ScalarValue{2.0});
    EXPECT_EQ(evaluator.evaluate(StrategyContext{data, 0}, runtime)[7], ScalarValue{102.0});
    std::weak_ptr<const CompiledStrategyGraph> detached_lifetime;
    const auto detached = [&] {
        const auto temporary = runtimePlan();
        detached_lifetime = temporary;
        return GraphRuntimeState{temporary};
    }();
    EXPECT_FALSE(detached_lifetime.expired());
    EXPECT_EQ(detached.parameters().value(ParameterId{1}), ScalarValue{std::int64_t{20}});
    EXPECT_EQ(detached.values().size(), 8u);
}
