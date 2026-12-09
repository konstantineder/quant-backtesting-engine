#include "strategy/dsl/graph_builder.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph_strategy.hpp"

#include <gtest/gtest.h>
#include <array>
#include <utility>

using namespace strategy::dsl;

namespace {
using BinaryOperator = Expression (*)(const Expression&, const Expression&);
constexpr std::array<BinaryOperator, 12> operators{
    &operator+, &operator-, &operator*, &operator/,
    &operator==, &operator!=, &operator<, &operator<=, &operator>, &operator>=,
    &operator&, &operator|};

InstrumentUniverse universe(InstrumentRegistry& registry) {
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    return InstrumentUniverse{{InstrumentId{"AAPL"}}, registry};
}

void output(StrategyGraph& graph, NodeId target, std::optional<NodeId> guard = {}) {
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, target}}, guard, EmissionMode::ON_CHANGE});
}

std::shared_ptr<const CompiledStrategyGraph> compile(StrategyGraph& graph, NodeId target) {
    InstrumentRegistry registry;
    const auto instruments = universe(registry);
    output(graph, target);
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, instruments));
}

HistoricalMarketData data() {
    OHLCVData bars;
    bars.close = MarketMatrix(4, 1);
    bars.close << 90.0, 110.0, 115.0, 95.0;
    bars.open = bars.close;
    bars.high = bars.close;
    bars.low = bars.close;
    bars.volume = bars.close;
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    return HistoricalMarketData{{start, start + std::chrono::days{1},
        start + std::chrono::days{2}, start + std::chrono::days{3}}, {"AAPL"}, bars};
}
}

TEST(ExpressionTest, AllBinaryOperatorsPreserveDependencyOrderAndComparisonOperation) {
    GraphBuilder builder;
    const auto left = builder.constant(4.0);
    const auto right = builder.constant(2.0);
    const std::array expected_comparisons{ComparisonOperator::EQUAL, ComparisonOperator::NOT_EQUAL,
        ComparisonOperator::LESS, ComparisonOperator::LESS_EQUAL,
        ComparisonOperator::GREATER, ComparisonOperator::GREATER_EQUAL};
    for (std::size_t i = 0; i < operators.size(); ++i) {
        const auto result = operators[i](left, right);
        const auto& node = builder.graph().node(result.nodeId());
        std::visit([&](const auto& value) {
            if constexpr (requires { value.left; value.right; }) {
                EXPECT_EQ(value.left, left.nodeId());
                EXPECT_EQ(value.right, right.nodeId());
            } else ADD_FAILURE() << "Expected binary node";
        }, node);
        if (i < 4) {
            const std::array<std::size_t, 4> expected{1, 2, 3, 4};
            EXPECT_EQ(node.index(), expected[i]);
        } else if (i < 10) {
            EXPECT_EQ(std::get<CompareNode>(node).operation, expected_comparisons[i - 4]);
        } else if (i == 10) EXPECT_TRUE(std::holds_alternative<AndNode>(node));
        else EXPECT_TRUE(std::holds_alternative<OrNode>(node));
    }
    const auto flag = builder.constant(true);
    const auto negated = !flag;
    EXPECT_EQ(std::get<NotNode>(builder.graph().node(negated.nodeId())).input, flag.nodeId());
}

TEST(ExpressionTest, RejectsCrossGraphOperationsBeforeAnyMutation) {
    GraphBuilder first;
    GraphBuilder second;
    const auto a = first.constant(true);
    const auto b = second.constant(false);
    const auto before_a = first.graph().size();
    const auto before_b = second.graph().size();
    for (const auto operation : operators) {
        EXPECT_THROW((void)operation(a, b), std::invalid_argument);
    }
    EXPECT_THROW((void)where(a, a, b), std::invalid_argument);
    EXPECT_THROW((void)where(a, b, a), std::invalid_argument);
    EXPECT_THROW((void)where(a, b, 0.0), std::invalid_argument);
    EXPECT_THROW((void)where(a, 1.0, b), std::invalid_argument);
    EXPECT_EQ(first.graph().size(), before_a);
    EXPECT_EQ(second.graph().size(), before_b);
}

TEST(ExpressionTest, ScalarOperandsPreserveTypesAndNonCommutativeOrder) {
    GraphBuilder builder;
    const auto value = builder.constant(2.0);
    const auto from_int = 7 - value;
    const auto from_float = value / 2.0f;
    const auto from_bool = builder.constant(true) & false;
    const auto& difference = std::get<SubtractNode>(builder.graph().node(from_int.nodeId()));
    const auto& ratio = std::get<DivideNode>(builder.graph().node(from_float.nodeId()));
    const auto& conjunction = std::get<AndNode>(builder.graph().node(from_bool.nodeId()));
    EXPECT_EQ(difference.right, value.nodeId());
    EXPECT_EQ(ratio.left, value.nodeId());
    EXPECT_EQ(std::get<ConstantNode>(builder.graph().node(difference.left)).value, ScalarValue{std::int64_t{7}});
    EXPECT_EQ(std::get<ConstantNode>(builder.graph().node(ratio.right)).value, ScalarValue{2.0});
    EXPECT_EQ(std::get<ConstantNode>(builder.graph().node(conjunction.right)).value, ScalarValue{false});
    const auto result = from_int + from_float;
    const auto plan = compile(builder.graph(), result.nodeId());
    GraphRuntimeState runtime{plan};
    const GraphEvaluator evaluator;
    const auto market = data();
    const auto values = evaluator.evaluate(StrategyContext{market, 0}, runtime);
    EXPECT_EQ(values[result.nodeId().value()], ScalarValue{6.0});
    EXPECT_EQ(values[from_bool.nodeId().value()], ScalarValue{false});
}

TEST(ExpressionTest, WhereSupportsAllBranchFormsAndPromotesSelectedInteger) {
    GraphBuilder builder;
    const auto flag = builder.constant(true);
    const auto integer = builder.constant(std::int64_t{2});
    const auto real = builder.constant(3.0);
    const std::array expressions{
        where(flag, integer, real), where(!flag, integer, 4.0),
        where(flag, 5, real), where(!flag, 6, 7.0)};
    const auto plan = compile(builder.graph(), expressions[0].nodeId());
    GraphRuntimeState runtime{plan};
    const auto market = data();
    const auto values = GraphEvaluator{}.evaluate(StrategyContext{market, 0}, runtime);
    const std::array expected{2.0, 4.0, 5.0, 7.0};
    for (std::size_t i = 0; i < expressions.size(); ++i) {
        EXPECT_EQ(values[expressions[i].nodeId().value()], ScalarValue{expected[i]});
    }
}

TEST(ExpressionTest, ErrorsRemainDeferredToCompilerAndEvaluator) {
    GraphBuilder builder;
    const auto division = builder.constant(1.0) / 0.0;
    const auto plan = compile(builder.graph(), division.nodeId());
    GraphRuntimeState runtime{plan};
    const auto market = data();
    EXPECT_THROW((void)GraphEvaluator{}.evaluate(StrategyContext{market, 0}, runtime), std::domain_error);
    GraphBuilder invalid;
    const auto value = invalid.constant(1.0) + true;
    EXPECT_THROW((void)compile(invalid.graph(), value.nodeId()), std::invalid_argument);
}

TEST(ExpressionTest, DslAndManualGraphHaveEquivalentValuesAndEmissionDecisions) {
    GraphBuilder builder;
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto threshold = builder.parameter({"threshold", 100.0});
    const auto signal = (price > threshold) & !(price >= 115.0);
    const auto weight = where(signal, (price - threshold) / 100.0, 0.0);
    output(builder.graph(), weight.nodeId());

    StrategyGraph manual;
    const auto p = manual.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto parameter = manual.addParameter({"threshold", 100.0});
    const auto t = manual.add(ParameterNode{parameter});
    const auto entry = manual.add(CompareNode{ComparisonOperator::GREATER, p, t});
    const auto cap = manual.add(ConstantNode{115.0});
    const auto capped = manual.add(CompareNode{ComparisonOperator::GREATER_EQUAL, p, cap});
    const auto uncapped = manual.add(NotNode{capped});
    const auto condition = manual.add(AndNode{entry, uncapped});
    const auto difference = manual.add(SubtractNode{p, t});
    const auto hundred = manual.add(ConstantNode{100.0});
    const auto ratio = manual.add(DivideNode{difference, hundred});
    const auto zero = manual.add(ConstantNode{0.0});
    const auto target = manual.add(WhereNode{condition, ratio, zero});
    output(manual, target);

    InstrumentRegistry registry;
    const auto instruments = universe(registry);
    const auto dsl_plan = std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(builder.graph(), instruments));
    const auto manual_plan = std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(manual, instruments));
    const std::array overrides{ParameterOverride{"threshold", 95.0}};
    GraphStrategy dsl_strategy{dsl_plan, overrides};
    GraphStrategy manual_strategy{manual_plan, overrides};
    GraphRuntimeState runtime{dsl_plan, overrides};
    const auto market = data();
    const std::array expected{0.0, 0.15, 0.0, 0.0};
    for (std::size_t i = 0; i < market.numDates(); ++i) {
        const StrategyContext context{market, i};
        const auto values = GraphEvaluator{}.evaluate(context, runtime);
        EXPECT_EQ(values[weight.nodeId().value()], ScalarValue{expected[i]});
        const auto actual = dsl_strategy.onBar(context);
        const auto reference = manual_strategy.onBar(context);
        ASSERT_EQ(actual.has_value(), reference.has_value());
        if (actual) {
            ASSERT_EQ(actual->index(), reference->index());
            const auto& actual_weights = std::get<TargetWeights>(*actual);
            const auto& reference_weights = std::get<TargetWeights>(*reference);
            ASSERT_EQ(actual_weights.size(), reference_weights.size());
            for (std::size_t j = 0; j < actual_weights.size(); ++j) {
                EXPECT_DOUBLE_EQ(actual_weights[j], reference_weights[j]);
            }
        }
    }
}

TEST(ExpressionTest, AllOperatorsSupportLiteralsOnBothSides) {
    GraphBuilder builder;
    const auto value = builder.constant(2.0);
    const auto flag = builder.constant(true);
    const std::array expressions{
        value + 3, 3 + value, value - 3, 3 - value,
        value * 3, 3 * value, value / 4, 4 / value,
        value == 2, 2 == value, value != 3, 3 != value,
        value < 3, 1 < value, value <= 2, 3 <= value,
        value > 1, 3 > value, value >= 3, 2 >= value,
        flag & false, false & flag, flag | false, false | flag};
    const std::array<ScalarValue, 24> expected{
        5.0, 5.0, -1.0, 1.0, 6.0, 6.0, 0.5, 2.0,
        true, true, true, true, true, true, true, false,
        true, true, false, true, false, false, true, true};
    const auto plan = compile(builder.graph(), value.nodeId());
    GraphRuntimeState runtime{plan};
    const auto market = data();
    const auto values = GraphEvaluator{}.evaluate(StrategyContext{market, 0}, runtime);
    for (std::size_t i = 0; i < expressions.size(); ++i) {
        EXPECT_EQ(values[expressions[i].nodeId().value()], expected[i]);
    }
}
