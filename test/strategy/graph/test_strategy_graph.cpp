#include "strategy/graph/scalar_value.hpp"
#include "strategy/graph/parameter_definition.hpp"
#include "strategy/graph/parameter_id.hpp"
#include "strategy/graph/graph_output.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>

static_assert(NodeId{0}.value() == 0);
static_assert(NodeId{1} == NodeId{1});
static_assert(NodeId{0} < NodeId{1});
static_assert(!std::is_convertible_v<std::size_t, NodeId>);
static_assert(!std::is_convertible_v<NodeId, std::size_t>);
static_assert(std::is_same_v<decltype(std::declval<StrategyGraph&>().node(NodeId{0})),
                             const Node&>);
static_assert(std::is_same_v<decltype(std::declval<StrategyGraph&>().nodes()),
                             std::span<const Node>>);
static_assert(std::is_nothrow_move_constructible_v<Node>);
static_assert(std::is_same_v<decltype(std::declval<StrategyGraph&>().outputDefinition()),
                             const std::optional<GraphOutputDefinition>&>);
static_assert(ParameterId{0}.value() == 0);
static_assert(ParameterId{1} == ParameterId{1});
static_assert(ParameterId{0} < ParameterId{1});
static_assert(!std::is_convertible_v<std::size_t, ParameterId>);
static_assert(!std::is_convertible_v<ParameterId, std::size_t>);
static_assert(!std::is_convertible_v<NodeId, ParameterId>);
static_assert(!std::is_convertible_v<ParameterId, NodeId>);
static_assert(std::is_same_v<decltype(std::declval<StrategyGraph&>().parameter(ParameterId{0})),
                             const ParameterDefinition&>);
static_assert(std::is_same_v<decltype(std::declval<StrategyGraph&>().parameters()),
                             std::span<const ParameterDefinition>>);
static_assert(std::is_nothrow_move_constructible_v<ParameterDefinition>);

namespace {

void expectDoubleConstant(const Node& node, double expected) {
    ASSERT_TRUE(std::holds_alternative<ConstantNode>(node));
    const auto& value = std::get<ConstantNode>(node).value;
    ASSERT_TRUE(std::holds_alternative<double>(value));
    EXPECT_DOUBLE_EQ(std::get<double>(value), expected);
}

template<typename T>
T binary(NodeId left, NodeId right) {
    if constexpr (std::is_same_v<T, CompareNode>) {
        return T{ComparisonOperator::EQUAL, left, right};
    } else {
        return T{left, right};
    }
}

} // namespace

TEST(StrategyGraphTest, NewGraphIsEmpty) {
    const StrategyGraph graph;
    EXPECT_EQ(graph.size(), 0u);
    EXPECT_TRUE(graph.nodes().empty());
    EXPECT_THROW((void)graph.node(NodeId{0}), std::out_of_range);
}

TEST(StrategyGraphTest, StoresFiniteConstantsWithConsecutiveIds) {
    StrategyGraph graph;
    std::size_t expected_id = 0;
    for (double value : {0.0, -2.5, 3.0, std::numeric_limits<double>::max(),
                         std::numeric_limits<double>::min()}) {
        const auto id = graph.add(ConstantNode{value});
        EXPECT_EQ(id.value(), expected_id++);
        ASSERT_TRUE(std::holds_alternative<ConstantNode>(graph.node(id)));
        expectDoubleConstant(graph.node(id), value);
    }
    EXPECT_EQ(graph.size(), expected_id);
    EXPECT_EQ(graph.nodes().size(), graph.size());
}

TEST(StrategyGraphTest, NonFiniteConstantsLeaveGraphAndNextIdUnchanged) {
    StrategyGraph graph;
    const auto first = graph.add(ConstantNode{7.0});
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)graph.add(ConstantNode{invalid}), std::invalid_argument);
        ASSERT_EQ(graph.size(), 1u);
        expectDoubleConstant(graph.node(first), 7);
    }
    EXPECT_EQ(graph.add(ConstantNode{8.0}), NodeId{1});
}

template<typename T>
class BinaryGraphNodeTest : public ::testing::Test {};
using BinaryNodes = ::testing::Types<AddNode, SubtractNode, MultiplyNode, DivideNode,
                                     CompareNode, AndNode, OrNode>;
TYPED_TEST_SUITE(BinaryGraphNodeTest, BinaryNodes);

TYPED_TEST(BinaryGraphNodeTest, StoresOperationAndOrderedDependencies) {
    StrategyGraph graph;
    const auto a = graph.add(ConstantNode{2.0});
    const auto b = graph.add(ConstantNode{3.0});
    // Deliberately reverse the IDs: subtraction/division operand order matters.
    const auto operation = graph.add(binary<TypeParam>(b, a));
    EXPECT_EQ(operation, NodeId{2});
    ASSERT_TRUE(std::holds_alternative<TypeParam>(graph.node(operation)));
    const auto& node = std::get<TypeParam>(graph.node(operation));
    EXPECT_EQ(node.left, b);
    EXPECT_EQ(node.right, a);
}

TYPED_TEST(BinaryGraphNodeTest, RejectsDependenciesInEmptyGraph) {
    StrategyGraph graph;
    EXPECT_THROW((void)graph.add(binary<TypeParam>(NodeId{0}, NodeId{0})), std::out_of_range);
    EXPECT_EQ(graph.size(), 0u);
    EXPECT_EQ(graph.add(ConstantNode{1.0}), NodeId{0});
}

TYPED_TEST(BinaryGraphNodeTest, RejectsEitherInvalidDependencyWithoutConsumingIds) {
    StrategyGraph graph;
    const auto a = graph.add(ConstantNode{2.0});
    const auto b = graph.add(ConstantNode{3.0});
    // 2 would refer to the new node itself; 3 is a future node.
    for (std::size_t invalid : {2u, 3u, 999u}) {
        EXPECT_THROW((void)graph.add(binary<TypeParam>(NodeId{invalid}, b)), std::out_of_range);
        EXPECT_THROW((void)graph.add(binary<TypeParam>(a, NodeId{invalid})), std::out_of_range);
        EXPECT_EQ(graph.size(), 2u);
        expectDoubleConstant(graph.node(a), 2);
        expectDoubleConstant(graph.node(b), 3);
    }
    EXPECT_EQ(graph.add(binary<TypeParam>(a, b)), NodeId{2});
}

TEST(StrategyGraphTest, SharedDependencyIsStoredOnce) {
    StrategyGraph graph;
    const auto a = graph.add(ConstantNode{2.0});
    const auto b = graph.add(ConstantNode{3.0});
    const auto sum = graph.add(AddNode{a, b});
    const auto product = graph.add(MultiplyNode{sum, a});
    EXPECT_EQ(graph.size(), 4u);
    EXPECT_EQ(std::get<AddNode>(graph.node(sum)).left, a);
    EXPECT_EQ(std::get<MultiplyNode>(graph.node(product)).right, a);
}

TEST(StrategyGraphTest, IdsRemainValidAfterManyInsertions) {
    StrategyGraph graph;
    const auto a = graph.add(ConstantNode{2.0});
    const auto b = graph.add(AddNode{a, a});
    for (std::size_t i = 0; i < 10'000; ++i)
        (void)graph.add(ConstantNode{static_cast<double>(i)});
    expectDoubleConstant(graph.node(a), 2);
    EXPECT_EQ(std::get<AddNode>(graph.node(b)).left, a);
    EXPECT_EQ(std::get<AddNode>(graph.node(b)).right, a);
    const auto last = graph.add(SubtractNode{b, a});
    EXPECT_EQ(std::get<SubtractNode>(graph.node(last)).left, b);
}

TEST(StrategyGraphTest, RejectsOutOfRangeReadWithoutChangingGraph) {
    StrategyGraph graph;
    const auto id = graph.add(ConstantNode{42.0});
    EXPECT_THROW((void)graph.node(NodeId{1}), std::out_of_range);
    EXPECT_THROW((void)graph.node(NodeId{std::numeric_limits<std::size_t>::max()}),
                 std::out_of_range);
    EXPECT_EQ(graph.size(), 1u);
    expectDoubleConstant(graph.node(id), 42);
}

TEST(StrategyGraphTest, CopiesOwnIndependentStorageAndCanBeExtendedIndependently) {
    StrategyGraph original;
    const auto a = original.add(ConstantNode{2.0});
    const auto b = original.add(AddNode{a, a});
    StrategyGraph copy = original;
    const auto c = copy.add(MultiplyNode{b, a});
    EXPECT_EQ(copy.size(), 3u);
    EXPECT_EQ(original.size(), 2u);
    const auto d = original.add(ConstantNode{9.0});
    EXPECT_EQ(c, d); // IDs are graph-local; storage/content are independent.
    EXPECT_TRUE(std::holds_alternative<MultiplyNode>(copy.node(c)));
    expectDoubleConstant(original.node(d), 9);
    EXPECT_EQ(std::get<AddNode>(copy.node(b)).left, a);
}

TEST(StrategyGraphTest, DivisionByZeroIsRepresentableWithoutEvaluation) {
    StrategyGraph graph;
    const auto numerator = graph.add(ConstantNode{1.0});
    const auto denominator = graph.add(ConstantNode{0.0});
    const auto id = graph.add(DivideNode{numerator, denominator});
    ASSERT_TRUE(std::holds_alternative<DivideNode>(graph.node(id)));
    EXPECT_EQ(std::get<DivideNode>(graph.node(id)).right, denominator);
}

TEST(StrategyGraphTest, ConstantsPreserveScalarTypesAndIntegerLimits) {
    StrategyGraph graph;
    const std::array<ScalarValue, 6> values{
        ScalarValue{2.0}, ScalarValue{std::int64_t{2}}, ScalarValue{true}, ScalarValue{false},
        ScalarValue{std::numeric_limits<std::int64_t>::min()},
        ScalarValue{std::numeric_limits<std::int64_t>::max()}
    };
    for (const auto& value : values) {
        const auto id = graph.add(ConstantNode{value});
        ASSERT_TRUE(std::holds_alternative<ConstantNode>(graph.node(id)));
        const auto& stored = std::get<ConstantNode>(graph.node(id)).value;
        EXPECT_EQ(stored.index(), value.index());
        EXPECT_EQ(stored, value);
    }
    EXPECT_EQ(graph.size(), values.size());
}

TEST(StrategyGraphTest, StoresAllComparisonOperatorsAndTheirInputs) {
    StrategyGraph graph;
    const auto left = graph.add(ConstantNode{std::int64_t{20}});
    const auto right = graph.add(ConstantNode{30.0});
    for (auto operation : {ComparisonOperator::EQUAL, ComparisonOperator::NOT_EQUAL,
                           ComparisonOperator::GREATER, ComparisonOperator::GREATER_EQUAL,
                           ComparisonOperator::LESS, ComparisonOperator::LESS_EQUAL}) {
        const auto id = graph.add(CompareNode{operation, left, right});
        ASSERT_TRUE(std::holds_alternative<CompareNode>(graph.node(id)));
        const auto& stored = std::get<CompareNode>(graph.node(id));
        EXPECT_EQ(stored.operation, operation);
        EXPECT_EQ(stored.left, left);
        EXPECT_EQ(stored.right, right);
    }
}

TEST(StrategyGraphTest, InvalidComparisonOperatorLeavesGraphAndNextIdUnchanged) {
    StrategyGraph graph;
    const auto left = graph.add(ConstantNode{1.0});
    const auto right = graph.add(ConstantNode{2.0});
    for (int invalid : {-1, 6, 99}) {
        EXPECT_THROW((void)graph.add(CompareNode{static_cast<ComparisonOperator>(invalid), left, right}),
                     std::invalid_argument);
        EXPECT_EQ(graph.size(), 2u);
        expectDoubleConstant(graph.node(left), 1.0);
        expectDoubleConstant(graph.node(right), 2.0);
    }
    EXPECT_EQ(graph.add(CompareNode{ComparisonOperator::LESS, left, right}), NodeId{2});
}

TEST(StrategyGraphTest, StoresNotNodeAndItsInput) {
    StrategyGraph graph;
    const auto input = graph.add(ConstantNode{false});
    const auto id = graph.add(NotNode{input});
    ASSERT_TRUE(std::holds_alternative<NotNode>(graph.node(id)));
    EXPECT_EQ(std::get<NotNode>(graph.node(id)).input, input);
}

TEST(StrategyGraphTest, InvalidNotInputLeavesGraphAndNextIdUnchanged) {
    StrategyGraph graph;
    EXPECT_THROW((void)graph.add(NotNode{NodeId{0}}), std::out_of_range);
    EXPECT_EQ(graph.size(), 0u);
    const auto input = graph.add(ConstantNode{true});
    for (std::size_t invalid : {1u, 2u, 999u}) {
        EXPECT_THROW((void)graph.add(NotNode{NodeId{invalid}}), std::out_of_range);
        EXPECT_EQ(graph.size(), 1u);
    }
    EXPECT_EQ(graph.add(NotNode{input}), NodeId{1});
}

TEST(StrategyGraphTest, WhereStoresConditionAndOrderedBranchesWithSharedDependencies) {
    StrategyGraph graph;
    const auto condition = graph.add(ConstantNode{true});
    const auto when_true = graph.add(ConstantNode{1.0});
    const auto when_false = graph.add(ConstantNode{0.0});
    const auto id = graph.add(WhereNode{condition, when_true, when_false});
    ASSERT_TRUE(std::holds_alternative<WhereNode>(graph.node(id)));
    const auto& stored = std::get<WhereNode>(graph.node(id));
    EXPECT_EQ(stored.condition, condition);
    EXPECT_EQ(stored.when_true, when_true);
    EXPECT_EQ(stored.when_false, when_false);
    const auto shared = graph.add(WhereNode{condition, when_true, when_true});
    EXPECT_EQ(graph.size(), 5u);
    EXPECT_EQ(std::get<WhereNode>(graph.node(shared)).when_false, when_true);
}

TEST(StrategyGraphTest, EveryWhereInputRejectsSelfFutureAndOutOfRangeReferences) {
    StrategyGraph graph;
    EXPECT_THROW((void)graph.add(WhereNode{NodeId{0}, NodeId{0}, NodeId{0}}), std::out_of_range);
    EXPECT_EQ(graph.size(), 0u);
    const auto condition = graph.add(ConstantNode{true});
    const auto yes = graph.add(ConstantNode{1.0});
    const auto no = graph.add(ConstantNode{0.0});
    for (std::size_t input = 0; input < 3; ++input) {
        for (std::size_t invalid : {3u, 4u, 999u}) {
            SCOPED_TRACE(::testing::Message() << "input=" << input << ", invalid=" << invalid);
            std::array ids{condition, yes, no};
            ids[input] = NodeId{invalid};
            EXPECT_THROW((void)graph.add(WhereNode{ids[0], ids[1], ids[2]}), std::out_of_range);
            EXPECT_EQ(graph.size(), 3u);
            expectDoubleConstant(graph.node(yes), 1.0);
            expectDoubleConstant(graph.node(no), 0.0);
        }
    }
    EXPECT_EQ(graph.add(WhereNode{condition, yes, no}), NodeId{3});
}

TEST(StrategyGraphTest, MarketDataFieldsAreSourceNodesWithGraphAssignedIds) {
    StrategyGraph graph;
    for (auto field : {MarketDataField::OPEN, MarketDataField::HIGH,
                       MarketDataField::LOW, MarketDataField::CLOSE,
                       MarketDataField::VOLUME}) {
        const auto expected = graph.size();
        const auto id = graph.add(MarketDataNode{InstrumentId{"UNRESOLVED"}, field});
        EXPECT_EQ(id, NodeId{expected});
        const auto& node = std::get<MarketDataNode>(graph.node(id));
        EXPECT_EQ(node.instrument, InstrumentId{"UNRESOLVED"});
        EXPECT_EQ(node.field, field);
    }
    const auto sum = graph.add(AddNode{NodeId{0}, NodeId{3}});
    EXPECT_EQ(std::get<AddNode>(graph.node(sum)).right, NodeId{3});
}

TEST(StrategyGraphTest, InvalidMarketDataFieldsPreserveGraphAndNextId) {
    StrategyGraph graph;
    const auto first = graph.add(ConstantNode{7.0});
    for (int invalid : {-1, 5, 99}) {
        EXPECT_THROW((void)graph.add(MarketDataNode{
            InstrumentId{"A"}, static_cast<MarketDataField>(invalid)}), std::invalid_argument);
        EXPECT_EQ(graph.size(), 1u);
        expectDoubleConstant(graph.node(first), 7.0);
    }
    EXPECT_EQ(graph.add(MarketDataNode{InstrumentId{"A"}, MarketDataField::CLOSE}), NodeId{1});
}

namespace {

void expectOutput(const StrategyGraph& graph, const GraphOutputDefinition& expected) {
    ASSERT_TRUE(graph.outputDefinition().has_value());
    const auto& actual = *graph.outputDefinition();
    EXPECT_EQ(actual.target_kind, expected.target_kind);
    EXPECT_EQ(actual.emission_mode, expected.emission_mode);
    EXPECT_EQ(actual.emit_when, expected.emit_when);
    ASSERT_EQ(actual.targets.size(), expected.targets.size());
    for (std::size_t i = 0; i < expected.targets.size(); ++i) {
        EXPECT_EQ(actual.targets[i].instrument, expected.targets[i].instrument);
        EXPECT_EQ(actual.targets[i].value, expected.targets[i].value);
    }
}

class GraphOutputTest : public ::testing::Test {
protected:
    StrategyGraph graph;
    const NodeId value = graph.add(ConstantNode{0.5});
    const NodeId condition = graph.add(ConstantNode{true});

    GraphOutputDefinition definition() const {
        return {TargetKind::WEIGHTS,
                {{InstrumentId{"B"}, value}, {InstrumentId{"A"}, value}},
                condition, EmissionMode::ON_CHANGE};
    }

    void SetUp() override { graph.setOutputDefinition(definition()); }
};

} // namespace

TEST(GraphOutputDefinitionTest, GraphCanBeBuiltWithoutOutputDefinition) {
    StrategyGraph graph;
    EXPECT_FALSE(graph.outputDefinition());
    (void)graph.add(ConstantNode{1.0});
    EXPECT_FALSE(graph.outputDefinition());
}

TEST(GraphOutputDefinitionTest, DefaultEmissionModeIsOnChange) {
    const GraphOutputDefinition output{TargetKind::WEIGHTS, {}, std::nullopt};
    EXPECT_EQ(output.emission_mode, EmissionMode::ON_CHANGE);
}

TEST_F(GraphOutputTest, StoresKindsModesOrderedTargetsAndSharedNodeReferences) {
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto mode : {EmissionMode::EVERY_BAR, EmissionMode::ON_CHANGE}) {
            auto output = definition();
            output.target_kind = kind;
            output.emission_mode = mode;
            graph.setOutputDefinition(output);
            expectOutput(graph, output);
            EXPECT_EQ(graph.size(), 2u);
        }
    }
}

TEST_F(GraphOutputTest, ReplacementCanChangeTargetsKindModeAndRemoveCondition) {
    const GraphOutputDefinition replacement{TargetKind::QUANTITIES,
        {{InstrumentId{"C"}, value}}, std::nullopt, EmissionMode::EVERY_BAR};
    graph.setOutputDefinition(replacement);
    expectOutput(graph, replacement);
    EXPECT_EQ(graph.size(), 2u);
    expectDoubleConstant(graph.node(value), 0.5);
}

TEST_F(GraphOutputTest, EmptyTargetsPreservePreviousDefinition) {
    auto invalid = definition();
    invalid.targets.clear();
    EXPECT_THROW(graph.setOutputDefinition(invalid), std::invalid_argument);
    expectOutput(graph, definition());
}

TEST_F(GraphOutputTest, DuplicateInstrumentIdsPreservePreviousDefinition) {
    for (const auto node : {value, condition}) {
        auto invalid = definition();
        invalid.targets.push_back({InstrumentId{"B"}, node});
        EXPECT_THROW(graph.setOutputDefinition(invalid), std::invalid_argument);
        expectOutput(graph, definition());
    }
}

TEST_F(GraphOutputTest, InvalidTargetReferencesPreservePreviousDefinition) {
    for (std::size_t position : {0u, 1u}) {
        for (auto invalid_id : {graph.size(), graph.size() + 1,
                               std::numeric_limits<std::size_t>::max()}) {
            auto invalid = definition();
            invalid.targets[position].value = NodeId{invalid_id};
            EXPECT_THROW(graph.setOutputDefinition(invalid), std::out_of_range);
            expectOutput(graph, definition());
            EXPECT_EQ(graph.size(), 2u);
        }
    }
}

TEST_F(GraphOutputTest, InvalidEmissionReferencesPreservePreviousDefinition) {
    for (auto invalid_id : {graph.size(), graph.size() + 1,
                           std::numeric_limits<std::size_t>::max()}) {
        auto invalid = definition();
        invalid.emit_when = NodeId{invalid_id};
        EXPECT_THROW(graph.setOutputDefinition(invalid), std::out_of_range);
        expectOutput(graph, definition());
    }
}

TEST_F(GraphOutputTest, InvalidEnumsPreservePreviousDefinition) {
    for (int invalid_value : {-1, 2, 99}) {
        auto invalid = definition();
        invalid.target_kind = static_cast<TargetKind>(invalid_value);
        EXPECT_THROW(graph.setOutputDefinition(invalid), std::invalid_argument);
        expectOutput(graph, definition());
        invalid = definition();
        invalid.emission_mode = static_cast<EmissionMode>(invalid_value);
        EXPECT_THROW(graph.setOutputDefinition(invalid), std::invalid_argument);
        expectOutput(graph, definition());
    }
}

TEST(GraphOutputDefinitionTest, FailedInitialDefinitionRemainsAbsent) {
    StrategyGraph graph;
    const GraphOutputDefinition invalid{TargetKind::WEIGHTS,
        {{InstrumentId{"A"}, NodeId{0}}}, std::nullopt};
    EXPECT_THROW(graph.setOutputDefinition(invalid), std::out_of_range);
    EXPECT_FALSE(graph.outputDefinition());
    EXPECT_EQ(graph.add(ConstantNode{0.0}), NodeId{0});
    graph.setOutputDefinition(invalid);
    expectOutput(graph, invalid);
}

TEST_F(GraphOutputTest, InstrumentResolutionAndValueTypesAreDeferredToCompiler) {
    // The builder only validates structure; no registry or type inference here.
    const GraphOutputDefinition output{TargetKind::QUANTITIES,
        {{InstrumentId{"UNREGISTERED"}, condition}}, value};
    graph.setOutputDefinition(output);
    expectOutput(graph, output);
}

TEST_F(GraphOutputTest, CallerAndGraphCopiesOwnIndependentOutputStorage) {
    auto caller_definition = definition();
    graph.setOutputDefinition(caller_definition);
    caller_definition.targets.clear();
    caller_definition.emit_when.reset();
    expectOutput(graph, definition());

    StrategyGraph copy = graph;
    const GraphOutputDefinition replacement{TargetKind::QUANTITIES,
        {{InstrumentId{"C"}, value}}, std::nullopt, EmissionMode::EVERY_BAR};
    copy.setOutputDefinition(replacement);
    expectOutput(copy, replacement);
    expectOutput(graph, definition());
}

TEST(GraphParameterTest, NewGraphHasNoParameters) {
    const StrategyGraph graph;
    EXPECT_TRUE(graph.parameters().empty());
    EXPECT_THROW((void)graph.parameter(ParameterId{0}), std::out_of_range);
}

TEST(GraphParameterTest, StoresAllScalarTypesAndPreservesValuesAndOrder) {
    StrategyGraph graph;
    const std::array<ParameterDefinition, 7> definitions{{
        {"threshold", 100.5},
        {"period", std::int64_t{20}},
        {"enabled", true},
        {"disabled", false},
        {"min_period", std::numeric_limits<std::int64_t>::min()},
        {"max_period", std::numeric_limits<std::int64_t>::max()},
        {"zero", 0.0}
    }};
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        const auto id = graph.addParameter(definitions[i]);
        EXPECT_EQ(id, ParameterId{i});
        EXPECT_EQ(graph.parameter(id).name, definitions[i].name);
        EXPECT_EQ(graph.parameter(id).default_value, definitions[i].default_value);
    }
    ASSERT_EQ(graph.parameters().size(), definitions.size());
    for (std::size_t i = 0; i < definitions.size(); ++i) {
        EXPECT_EQ(graph.parameters()[i].name, definitions[i].name);
        EXPECT_EQ(graph.parameters()[i].default_value, definitions[i].default_value);
    }
}

TEST(GraphParameterTest, ParameterIdsAreIndependentOfNodeIds) {
    StrategyGraph graph;
    EXPECT_EQ(graph.add(ConstantNode{1.0}), NodeId{0});
    EXPECT_EQ(graph.add(ConstantNode{2.0}), NodeId{1});
    const auto first = graph.addParameter({"threshold", 100.0});
    EXPECT_EQ(first, ParameterId{0});
    EXPECT_EQ(graph.add(ParameterNode{first}), NodeId{2});
    EXPECT_EQ(graph.addParameter({"period", std::int64_t{20}}), ParameterId{1});
    EXPECT_EQ(graph.size(), 3u);
    EXPECT_EQ(graph.parameters().size(), 2u);
}

TEST(GraphParameterTest, EmptyOrDuplicateNamesPreserveStateAndNextIds) {
    StrategyGraph graph;
    const auto parameter = graph.addParameter({"threshold", 100.0});
    const auto node = graph.add(ParameterNode{parameter});
    for (const auto& name : {"", "threshold"}) {
        EXPECT_THROW((void)graph.addParameter({name, false}), std::invalid_argument);
        ASSERT_EQ(graph.parameters().size(), 1u);
        EXPECT_EQ(graph.parameter(parameter).name, "threshold");
        EXPECT_EQ(graph.parameter(parameter).default_value, ScalarValue{100.0});
        EXPECT_EQ(graph.size(), 1u);
        EXPECT_EQ(std::get<ParameterNode>(graph.node(node)).parameter, parameter);
    }
    EXPECT_EQ(graph.addParameter({"next", true}), ParameterId{1});
    EXPECT_EQ(graph.add(ConstantNode{0.0}), NodeId{1});
}

TEST(GraphParameterTest, ParameterNamesAreComparedExactlyAndCaseSensitively) {
    StrategyGraph graph;
    EXPECT_EQ(graph.addParameter({"threshold", 1.0}), ParameterId{0});
    EXPECT_EQ(graph.addParameter({"Threshold", 2.0}), ParameterId{1});
    EXPECT_EQ(graph.addParameter({"threshold ", 3.0}), ParameterId{2});
}

TEST(GraphParameterTest, NonFiniteDefaultsPreserveStateAndNameCanBeReused) {
    StrategyGraph graph;
    const auto first = graph.addParameter({"existing", std::int64_t{10}});
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        EXPECT_THROW((void)graph.addParameter({"candidate", invalid}), std::invalid_argument);
        ASSERT_EQ(graph.parameters().size(), 1u);
        EXPECT_EQ(graph.parameter(first).default_value, ScalarValue{std::int64_t{10}});
        EXPECT_TRUE(graph.nodes().empty());
    }
    EXPECT_EQ(graph.addParameter({"candidate", std::numeric_limits<double>::max()}),
              ParameterId{1});
    EXPECT_EQ(graph.addParameter({"negative", -std::numeric_limits<double>::max()}),
              ParameterId{2});
}

TEST(GraphParameterTest, InvalidReadsPreserveParameterStorage) {
    StrategyGraph graph;
    const auto id = graph.addParameter({"enabled", true});
    for (auto invalid : {std::size_t{1}, std::size_t{2},
                         std::numeric_limits<std::size_t>::max()}) {
        EXPECT_THROW((void)graph.parameter(ParameterId{invalid}), std::out_of_range);
        EXPECT_EQ(graph.parameters().size(), 1u);
        EXPECT_EQ(graph.parameter(id).default_value, ScalarValue{true});
    }
    EXPECT_EQ(graph.addParameter({"next", false}), ParameterId{1});
}

TEST(GraphParameterTest, ParameterNodesRequireExistingParametersNotExistingNodes) {
    StrategyGraph graph;
    (void)graph.add(ConstantNode{1.0});
    // NodeId{0} exists, but ParameterId{0} does not yet exist.
    EXPECT_THROW((void)graph.add(ParameterNode{ParameterId{0}}), std::out_of_range);
    EXPECT_EQ(graph.size(), 1u);
    EXPECT_TRUE(graph.parameters().empty());
    const auto parameter = graph.addParameter({"threshold", 100.0});
    for (auto invalid : {std::size_t{1}, std::size_t{2},
                         std::numeric_limits<std::size_t>::max()}) {
        EXPECT_THROW((void)graph.add(ParameterNode{ParameterId{invalid}}), std::out_of_range);
        EXPECT_EQ(graph.size(), 1u);
        EXPECT_EQ(graph.parameters().size(), 1u);
    }
    EXPECT_EQ(graph.add(ParameterNode{parameter}), NodeId{1});
}

TEST(GraphParameterTest, MultipleNodesShareParameterAndParticipateInExpressionsAndOutput) {
    StrategyGraph graph;
    const auto threshold = graph.addParameter({"entry_threshold", 100.0});
    const auto first = graph.add(ParameterNode{threshold});
    const auto second = graph.add(ParameterNode{threshold});
    EXPECT_NE(first, second);
    EXPECT_EQ(graph.parameters().size(), 1u);
    EXPECT_EQ(std::get<ParameterNode>(graph.node(first)).parameter, threshold);
    EXPECT_EQ(std::get<ParameterNode>(graph.node(second)).parameter, threshold);
    const auto close = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto signal = graph.add(CompareNode{ComparisonOperator::GREATER, close, first});
    const auto sum = graph.add(AddNode{first, second});
    EXPECT_EQ(std::get<CompareNode>(graph.node(signal)).right, first);
    EXPECT_EQ(std::get<AddNode>(graph.node(sum)).right, second);
    const GraphOutputDefinition output{TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, first}}, signal};
    graph.setOutputDefinition(output);
    expectOutput(graph, output);
}

TEST(GraphParameterTest, ParameterIdsRemainValidAfterStorageGrowth) {
    StrategyGraph graph;
    const auto id = graph.addParameter({"threshold", 100.0});
    const auto node = graph.add(ParameterNode{id});
    for (std::size_t i = 0; i < 256; ++i) {
        EXPECT_EQ(graph.addParameter({"p" + std::to_string(i), std::int64_t{20}}),
                  ParameterId{i + 1});
    }
    EXPECT_EQ(graph.parameter(id).name, "threshold");
    EXPECT_EQ(graph.parameter(id).default_value, ScalarValue{100.0});
    EXPECT_EQ(std::get<ParameterNode>(graph.node(node)).parameter, id);
}

TEST(GraphParameterTest, CallerDefinitionAndGraphCopiesOwnIndependentStorage) {
    StrategyGraph original;
    ParameterDefinition definition{"threshold", 100.0};
    const auto parameter = original.addParameter(definition);
    definition.name = "changed";
    definition.default_value = false;
    const auto node = original.add(ParameterNode{parameter});
    StrategyGraph copy = original;
    EXPECT_NE(copy.parameters().data(), original.parameters().data());
    EXPECT_EQ(copy.addParameter({"copy_only", true}), ParameterId{1});
    EXPECT_EQ(original.addParameter({"original_only", std::int64_t{20}}), ParameterId{1});
    EXPECT_EQ(copy.parameter(ParameterId{1}).name, "copy_only");
    EXPECT_EQ(original.parameter(ParameterId{1}).name, "original_only");
    EXPECT_EQ(copy.parameter(parameter).name, "threshold");
    EXPECT_EQ(original.parameter(parameter).default_value, ScalarValue{100.0});
    EXPECT_EQ(std::get<ParameterNode>(copy.node(node)).parameter, parameter);
    EXPECT_EQ(copy.add(ParameterNode{ParameterId{1}}), NodeId{1});
    EXPECT_EQ(original.size(), 1u);
}
