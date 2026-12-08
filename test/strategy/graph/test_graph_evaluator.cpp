#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(std::is_same_v<decltype(std::declval<GraphEvaluator&>().evaluate(
    std::declval<const StrategyContext&>())), std::span<const ScalarValue>>);

namespace {

HistoricalMarketData makeEvaluatorData(
    const std::vector<std::string>& ids = {"AAPL", "MSFT"},
    std::span<const double> volumes = {}
) {
    const auto columns = static_cast<Eigen::Index>(ids.size());
    OHLCVData bars;
    bars.open = MarketMatrix(2, columns);
    bars.high = MarketMatrix(2, columns);
    bars.low = MarketMatrix(2, columns);
    bars.close = MarketMatrix(2, columns);
    bars.volume = MarketMatrix(2, columns);
    for (Eigen::Index t = 0; t < 2; ++t) {
        for (Eigen::Index col = 0; col < columns; ++col) {
            const double open = 100.0 + 10.0 * t + 50.0 * col;
            bars.open(t, col) = open;
            bars.high(t, col) = open + 3;
            bars.low(t, col) = open - 2;
            bars.close(t, col) = open + 1;
            bars.volume(t, col) = volumes.empty() ? 1000.0 + 100.0 * t + 200.0 * col : volumes[t];
        }
    }
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    return HistoricalMarketData{{start, start + std::chrono::days{1}}, ids, bars};
}

std::shared_ptr<const CompiledStrategyGraph> makeEvaluatorPlan(StrategyGraph graph) {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    registry.registerInstrument(Equity{"MSFT", "MSFT"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}, InstrumentId{"MSFT"}}, registry};
    if (!graph.outputDefinition()) {
        const auto target = graph.add(ConstantNode{1.0});
        graph.setOutputDefinition({TargetKind::WEIGHTS,
            {{InstrumentId{"AAPL"}, target}, {InstrumentId{"MSFT"}, target}}, std::nullopt});
    }
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}

void expectCompiledTypes(const CompiledStrategyGraph& graph, std::span<const ScalarValue> values) {
    ASSERT_EQ(values.size(), graph.types().size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        SCOPED_TRACE(i);
        EXPECT_EQ(scalarTypeOf(values[i]), graph.types()[i]);
    }
}

template<typename Exception>
void expectNodeError(GraphEvaluator& evaluator, const StrategyContext& context, NodeId node) {
    try {
        (void)evaluator.evaluate(context);
        FAIL() << "Expected numerical error";
    } catch (const Exception& error) {
        EXPECT_NE(std::string(error.what()).find("Node " + std::to_string(node.value()) + ":"),
                  std::string::npos);
    }
}

class GraphEvaluatorTest : public ::testing::Test {
protected:
    const HistoricalMarketData data = makeEvaluatorData();
    const StrategyContext context{data, 0};
};

} // namespace

TEST_F(GraphEvaluatorTest, NullPlanIsRejectedBeforeDereference) {
    EXPECT_THROW((void)GraphEvaluator{nullptr}, std::invalid_argument);
}

TEST_F(GraphEvaluatorTest, ConstantsKeepAllThreeScalarTypes) {
    StrategyGraph graph;
    const auto real = graph.add(ConstantNode{1.25});
    const auto integer = graph.add(ConstantNode{std::int64_t{-20}});
    const auto boolean = graph.add(ConstantNode{false});
    const auto plan = makeEvaluatorPlan(graph);
    GraphEvaluator evaluator{plan};
    const auto values = evaluator.evaluate(context);
    EXPECT_EQ(values[real.value()], ScalarValue{1.25});
    EXPECT_EQ(values[integer.value()], ScalarValue{std::int64_t{-20}});
    EXPECT_EQ(values[boolean.value()], ScalarValue{false});
    expectCompiledTypes(*plan, values);
}

TEST_F(GraphEvaluatorTest, ParametersUseDefaultsAndOverridesInTheirOriginalTypes) {
    StrategyGraph graph;
    const auto p0 = graph.addParameter({"real", 1.0});
    const auto p1 = graph.addParameter({"integer", std::int64_t{20}});
    const auto p2 = graph.addParameter({"boolean", true});
    const auto a = graph.add(ParameterNode{p0});
    const auto b = graph.add(ParameterNode{p1});
    const auto c = graph.add(ParameterNode{p2});
    const auto plan = makeEvaluatorPlan(graph);
    GraphEvaluator defaults{plan};
    const auto default_values = defaults.evaluate(context);
    EXPECT_EQ(default_values[a.value()], ScalarValue{1.0});
    EXPECT_EQ(default_values[b.value()], ScalarValue{std::int64_t{20}});
    EXPECT_EQ(default_values[c.value()], ScalarValue{true});
    const std::array overrides{ParameterOverride{"integer", std::int64_t{50}},
        ParameterOverride{"real", 0.5}, ParameterOverride{"boolean", false}};
    GraphEvaluator custom{plan, overrides};
    const auto values = custom.evaluate(context);
    EXPECT_EQ(values[a.value()], ScalarValue{0.5});
    EXPECT_EQ(values[b.value()], ScalarValue{std::int64_t{50}});
    EXPECT_EQ(values[c.value()], ScalarValue{false});
    expectCompiledTypes(*plan, values);
    const std::array invalid{ParameterOverride{"integer", 50.0}};
    EXPECT_THROW((void)(GraphEvaluator{plan, invalid}), std::invalid_argument);
}

TEST_F(GraphEvaluatorTest, ReadsAllMarketFieldsForEachInstrumentOnCurrentBar) {
    StrategyGraph graph;
    for (const auto* instrument : {"AAPL", "MSFT"}) {
        for (auto field : {MarketDataField::OPEN, MarketDataField::HIGH,
                           MarketDataField::LOW, MarketDataField::CLOSE, MarketDataField::VOLUME}) {
            (void)graph.add(MarketDataNode{InstrumentId{instrument}, field});
        }
    }
    const auto plan = makeEvaluatorPlan(graph);
    GraphEvaluator evaluator{plan};
    const std::array expected{100.0, 103.0, 98.0, 101.0, 1000.0,
                             150.0, 153.0, 148.0, 151.0, 1200.0};
    const auto values = evaluator.evaluate(context);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(values[i], ScalarValue{expected[i]});
    }
    expectCompiledTypes(*plan, values);
    const auto later = evaluator.evaluate(StrategyContext{data, 1});
    EXPECT_EQ(later[0], ScalarValue{110.0});
    EXPECT_EQ(later[8], ScalarValue{161.0});
}

template<typename T>
class ArithmeticEvaluationTest : public GraphEvaluatorTest {};
using ArithmeticOperations = ::testing::Types<AddNode, SubtractNode, MultiplyNode, DivideNode>;
TYPED_TEST_SUITE(ArithmeticEvaluationTest, ArithmeticOperations);

TYPED_TEST(ArithmeticEvaluationTest, ComputesAllOrderedNumericTypeCombinations) {
    for (bool left_integer : {false, true}) {
        for (bool right_integer : {false, true}) {
            StrategyGraph graph;
            const auto left = graph.add(ConstantNode{left_integer ? ScalarValue{std::int64_t{6}} : ScalarValue{6.0}});
            const auto right = graph.add(ConstantNode{right_integer ? ScalarValue{std::int64_t{2}} : ScalarValue{2.0}});
            const auto result = graph.add(TypeParam{left, right});
            const auto plan = makeEvaluatorPlan(graph);
            GraphEvaluator evaluator{plan};
            const auto values = evaluator.evaluate(this->context);
            constexpr double expected = std::is_same_v<TypeParam, AddNode> ? 8.0 :
                std::is_same_v<TypeParam, SubtractNode> ? 4.0 :
                std::is_same_v<TypeParam, MultiplyNode> ? 12.0 : 3.0;
            if (left_integer && right_integer && !std::is_same_v<TypeParam, DivideNode>) {
                EXPECT_EQ(values[result.value()], ScalarValue{static_cast<std::int64_t>(expected)});
            } else {
                EXPECT_EQ(values[result.value()], ScalarValue{expected});
            }
            expectCompiledTypes(*plan, values);
        }
    }
}

template<typename T>
class IntegerEvaluationTest : public GraphEvaluatorTest {};
using IntegerOperations = ::testing::Types<AddNode, SubtractNode, MultiplyNode>;
TYPED_TEST_SUITE(IntegerEvaluationTest, IntegerOperations);

TYPED_TEST(IntegerEvaluationTest, ChecksOverflowAndRepresentableBoundariesBeforeArithmetic) {
    constexpr auto min = std::numeric_limits<std::int64_t>::min();
    constexpr auto max = std::numeric_limits<std::int64_t>::max();
    struct Case { std::int64_t left; std::int64_t right; std::optional<std::int64_t> expected; };
    std::vector<Case> cases;
    if constexpr (std::is_same_v<TypeParam, AddNode>) {
        cases = {{max, 1, {}}, {min, -1, {}}, {max, max, {}}, {min, min, {}},
                 {max, 0, max}, {min, 0, min}, {min, max, -1}, {max - 1, 1, max}};
    } else if constexpr (std::is_same_v<TypeParam, SubtractNode>) {
        cases = {{min, 1, {}}, {max, -1, {}}, {0, min, {}}, {max, min, {}},
                 {min, 0, min}, {max, 0, max}, {min, min, 0}, {-1, min, max}, {min + 1, 1, min}};
    } else {
        cases = {{max, 2, {}}, {2, max, {}}, {min, -1, {}}, {-1, min, {}},
                 {min, 2, {}}, {2, min, {}}, {min, min, {}}, {max, max, {}},
                 {min, 1, min}, {1, min, min}, {min, 0, 0}, {0, min, 0},
                 {max, -1, -max}, {-2, -3, 6}, {-3, 2, -6}, {2, -3, -6},
                 {min / 2, 2, min}, {max / 2, 2, max - 1}};
    }
    for (const auto& test : cases) {
        SCOPED_TRACE(::testing::Message() << test.left << ", " << test.right);
        StrategyGraph graph;
        const auto left = graph.add(ConstantNode{test.left});
        const auto right = graph.add(ConstantNode{test.right});
        const auto result = graph.add(TypeParam{left, right});
        GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
        if (test.expected) {
            EXPECT_EQ(evaluator.evaluate(this->context)[result.value()], ScalarValue{*test.expected});
        } else {
            expectNodeError<std::overflow_error>(evaluator, this->context, result);
        }
    }
}

TYPED_TEST(ArithmeticEvaluationTest, RejectsNonFiniteFloatingPointResults) {
    const auto max = std::numeric_limits<double>::max();
    const double left_value = std::is_same_v<TypeParam, SubtractNode> ? -max : max;
    const double right_value = std::is_same_v<TypeParam, MultiplyNode> ? 2.0 :
        std::is_same_v<TypeParam, DivideNode> ? std::numeric_limits<double>::min() : max;
    StrategyGraph graph;
    const auto left = graph.add(ConstantNode{left_value});
    const auto right = graph.add(ConstantNode{right_value});
    const auto result = graph.add(TypeParam{left, right});
    GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
    expectNodeError<std::overflow_error>(evaluator, this->context, result);
}

TEST_F(GraphEvaluatorTest, RejectsPositiveNegativeAndIntegerZeroDivisors) {
    for (auto zero : {ScalarValue{0.0}, ScalarValue{-0.0}, ScalarValue{std::int64_t{0}}}) {
        StrategyGraph graph;
        const auto left = graph.add(ConstantNode{1.0});
        const auto right = graph.add(ConstantNode{zero});
        const auto result = graph.add(DivideNode{left, right});
        GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
        expectNodeError<std::domain_error>(evaluator, context, result);
    }
}

TEST_F(GraphEvaluatorTest, IntegerDivisionReturnsFractionalDoubleAndHandlesMinOverMinusOne) {
    StrategyGraph graph;
    const auto three = graph.add(ConstantNode{std::int64_t{3}});
    const auto two = graph.add(ConstantNode{std::int64_t{2}});
    const auto ratio = graph.add(DivideNode{three, two});
    const auto min = graph.add(ConstantNode{std::numeric_limits<std::int64_t>::min()});
    const auto minus_one = graph.add(ConstantNode{std::int64_t{-1}});
    const auto large = graph.add(DivideNode{min, minus_one});
    GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
    const auto values = evaluator.evaluate(context);
    EXPECT_EQ(values[ratio.value()], ScalarValue{1.5});
    EXPECT_EQ(values[large.value()], ScalarValue{9223372036854775808.0});
}

TEST_F(GraphEvaluatorTest, ComputesAllNumericComparisonsIncludingMixedTypes) {
    constexpr std::array operations{ComparisonOperator::EQUAL, ComparisonOperator::NOT_EQUAL,
        ComparisonOperator::GREATER, ComparisonOperator::GREATER_EQUAL,
        ComparisonOperator::LESS, ComparisonOperator::LESS_EQUAL};
    constexpr std::array<std::array<bool, 6>, 3> expected{{
        {false, true, false, false, true, true},
        {true, false, false, true, false, true},
        {false, true, true, true, false, false}
    }};
    for (int ordering = 0; ordering < 3; ++ordering) {
        for (bool left_integer : {false, true}) {
            for (bool right_integer : {false, true}) {
                StrategyGraph graph;
                const auto n = static_cast<std::int64_t>(ordering + 1);
                const auto left = graph.add(ConstantNode{left_integer ? ScalarValue{n} : ScalarValue{static_cast<double>(n)}});
                const auto right = graph.add(ConstantNode{right_integer ? ScalarValue{std::int64_t{2}} : ScalarValue{2.0}});
                for (auto op : operations) { (void)graph.add(CompareNode{op, left, right}); }
                const auto plan = makeEvaluatorPlan(graph);
                GraphEvaluator evaluator{plan};
                const auto values = evaluator.evaluate(context);
                for (std::size_t op = 0; op < operations.size(); ++op) {
                    EXPECT_EQ(values[2 + op], ScalarValue{expected[ordering][op]});
                }
                expectCompiledTypes(*plan, values);
            }
        }
    }
}

TEST_F(GraphEvaluatorTest, IntegerComparisonsPreservePrecisionAboveDoubleIntegerRange) {
    StrategyGraph graph;
    const auto a = graph.add(ConstantNode{std::int64_t{9007199254740992}});
    const auto b = graph.add(ConstantNode{std::int64_t{9007199254740993}});
    const auto equal = graph.add(CompareNode{ComparisonOperator::EQUAL, a, b});
    const auto less = graph.add(CompareNode{ComparisonOperator::LESS, a, b});
    GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
    const auto values = evaluator.evaluate(context);
    EXPECT_EQ(values[equal.value()], ScalarValue{false});
    EXPECT_EQ(values[less.value()], ScalarValue{true});
}

TEST_F(GraphEvaluatorTest, BooleanEqualityAndLogicMatchTruthTables) {
    for (bool a : {false, true}) {
        for (bool b : {false, true}) {
            StrategyGraph graph;
            const auto left = graph.add(ConstantNode{a});
            const auto right = graph.add(ConstantNode{b});
            const auto equal = graph.add(CompareNode{ComparisonOperator::EQUAL, left, right});
            const auto unequal = graph.add(CompareNode{ComparisonOperator::NOT_EQUAL, left, right});
            const auto both = graph.add(AndNode{left, right});
            const auto either = graph.add(OrNode{left, right});
            const auto inverse = graph.add(NotNode{left});
            const auto plan = makeEvaluatorPlan(graph);
            GraphEvaluator evaluator{plan};
            const auto values = evaluator.evaluate(context);
            EXPECT_EQ(values[equal.value()], ScalarValue{a == b});
            EXPECT_EQ(values[unequal.value()], ScalarValue{a != b});
            EXPECT_EQ(values[both.value()], ScalarValue{a && b});
            EXPECT_EQ(values[either.value()], ScalarValue{a || b});
            EXPECT_EQ(values[inverse.value()], ScalarValue{!a});
            expectCompiledTypes(*plan, values);
        }
    }
}

TEST_F(GraphEvaluatorTest, WhereSelectsEitherBranchWithRequiredNumericPromotion) {
    const std::array<ScalarValue, 3> yes_values{1.25, std::int64_t{2}, true};
    const std::array<ScalarValue, 3> no_values{3.5, std::int64_t{4}, false};
    for (std::size_t yes_type = 0; yes_type < 3; ++yes_type) {
        for (std::size_t no_type = 0; no_type < 3; ++no_type) {
            if ((yes_type == 2) != (no_type == 2)) { continue; }
            for (bool condition_value : {false, true}) {
                StrategyGraph graph;
                const auto condition = graph.add(ConstantNode{condition_value});
                const auto yes = graph.add(ConstantNode{yes_values[yes_type]});
                const auto no = graph.add(ConstantNode{no_values[no_type]});
                const auto result = graph.add(WhereNode{condition, yes, no});
                const auto plan = makeEvaluatorPlan(graph);
                GraphEvaluator evaluator{plan};
                const auto values = evaluator.evaluate(context);
                ScalarValue expected = condition_value ? yes_values[yes_type] : no_values[no_type];
                if ((yes_type == 0 || no_type == 0) && std::holds_alternative<std::int64_t>(expected)) {
                    expected = static_cast<double>(std::get<std::int64_t>(expected));
                }
                EXPECT_EQ(values[result.value()], expected);
                expectCompiledTypes(*plan, values);
            }
        }
    }
}

TEST_F(GraphEvaluatorTest, EagerEvaluationRejectsUnusedAndUnselectedFailingNodes) {
    for (bool select_failure : {false, true}) {
        StrategyGraph graph;
        const auto condition = graph.add(ConstantNode{select_failure});
        const auto one = graph.add(ConstantNode{1.0});
        const auto zero = graph.add(ConstantNode{0.0});
        const auto invalid = graph.add(DivideNode{one, zero});
        (void)graph.add(WhereNode{condition, invalid, one});
        GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
        expectNodeError<std::domain_error>(evaluator, context, invalid);
    }
    StrategyGraph graph;
    const auto zero = graph.add(ConstantNode{std::int64_t{0}});
    const auto invalid = graph.add(DivideNode{zero, zero});
    GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
    expectNodeError<std::domain_error>(evaluator, context, invalid);
}

TEST_F(GraphEvaluatorTest, LogicalNodesDoNotSkipFailingDependencies) {
    for (bool flag : {false, true}) {
        StrategyGraph graph;
        const auto first = graph.add(ConstantNode{flag});
        const auto one = graph.add(ConstantNode{1.0});
        const auto zero = graph.add(ConstantNode{0.0});
        const auto invalid = graph.add(DivideNode{one, zero});
        const auto comparison = graph.add(CompareNode{ComparisonOperator::GREATER, invalid, zero});
        (void)graph.add(AndNode{first, comparison});
        (void)graph.add(OrNode{first, comparison});
        GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
        expectNodeError<std::domain_error>(evaluator, context, invalid);
    }
}

TEST_F(GraphEvaluatorTest, ReusesBufferAndRecomputesForwardDependenciesForEachBar) {
    StrategyGraph graph;
    const auto price = graph.add(MarketDataNode{InstrumentId{"MSFT"}, MarketDataField::CLOSE});
    const auto two = graph.add(ConstantNode{std::int64_t{2}});
    const auto product = graph.add(MultiplyNode{price, two});
    const auto sum = graph.add(AddNode{product, price});
    GraphEvaluator evaluator{makeEvaluatorPlan(graph)};
    const auto first_view = evaluator.evaluate(context);
    const auto* storage = first_view.data();
    EXPECT_EQ(first_view[sum.value()], ScalarValue{453.0});
    const auto later = evaluator.evaluate(StrategyContext{data, 1});
    EXPECT_EQ(later.data(), storage);
    EXPECT_EQ(first_view[sum.value()], ScalarValue{483.0});
    EXPECT_EQ(evaluator.evaluate(context)[sum.value()], ScalarValue{453.0});
}

TEST_F(GraphEvaluatorTest, ContextInstrumentCountNamesAndOrderingMustMatch) {
    GraphEvaluator evaluator{makeEvaluatorPlan(StrategyGraph{})};
    for (const auto& ids : {std::vector<std::string>{"AAPL"},
                            std::vector<std::string>{"MSFT", "AAPL"},
                            std::vector<std::string>{"AAPL", "OTHER"},
                            std::vector<std::string>{"AAPL", "MSFT", "OTHER"}}) {
        const auto mismatched = makeEvaluatorData(ids);
        EXPECT_THROW((void)evaluator.evaluate(StrategyContext{mismatched, 0}), std::invalid_argument);
    }
    EXPECT_NO_THROW((void)evaluator.evaluate(context));
}

TEST_F(GraphEvaluatorTest, IndependentEvaluatorsSharePlanButNotValuesOrOverrides) {
    StrategyGraph graph;
    const auto parameter = graph.addParameter({"scale", 1.0});
    const auto source = graph.add(ParameterNode{parameter});
    const auto price = graph.add(MarketDataNode{InstrumentId{"MSFT"}, MarketDataField::CLOSE});
    const auto result = graph.add(MultiplyNode{price, source});
    auto plan = makeEvaluatorPlan(graph);
    const std::array overrides{ParameterOverride{"scale", 2.0}};
    GraphEvaluator first{plan};
    GraphEvaluator second{plan, overrides};
    plan.reset();
    const auto first_view = first.evaluate(context);
    const auto second_view = second.evaluate(context);
    EXPECT_NE(first_view.data(), second_view.data());
    EXPECT_EQ(first_view[result.value()], ScalarValue{151.0});
    EXPECT_EQ(second_view[result.value()], ScalarValue{302.0});
    (void)second.evaluate(StrategyContext{data, 1});
    EXPECT_EQ(first_view[result.value()], ScalarValue{151.0});
    EXPECT_EQ(second_view[result.value()], ScalarValue{322.0});
}

TEST_F(GraphEvaluatorTest, CanRecoverAfterDivisionFailureWithFullyRecomputedValues) {
    const std::array volumes{0.0, 2.0};
    const auto market = makeEvaluatorData({"AAPL", "MSFT"}, volumes);
    StrategyGraph graph;
    const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});
    const auto ratio = graph.add(DivideNode{price, volume});
    const auto doubled = graph.add(AddNode{ratio, ratio});
    const auto plan = makeEvaluatorPlan(graph);
    GraphEvaluator evaluator{plan};
    expectNodeError<std::domain_error>(evaluator, StrategyContext{market, 0}, ratio);
    const auto result = evaluator.evaluate(StrategyContext{market, 1});
    EXPECT_EQ(result[ratio.value()], ScalarValue{55.5});
    EXPECT_EQ(result[doubled.value()], ScalarValue{111.0});
    expectCompiledTypes(*plan, result);
}
