#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

constexpr std::array scalar_types{ScalarType::DOUBLE, ScalarType::INT64, ScalarType::BOOL};
constexpr std::array comparison_ops{
    ComparisonOperator::EQUAL, ComparisonOperator::NOT_EQUAL,
    ComparisonOperator::GREATER, ComparisonOperator::GREATER_EQUAL,
    ComparisonOperator::LESS, ComparisonOperator::LESS_EQUAL
};

ScalarValue valueFor(ScalarType type) {
    switch (type) {
        case ScalarType::DOUBLE: return 1.5;
        case ScalarType::INT64: return std::int64_t{2};
        case ScalarType::BOOL: return true;
    }
    throw std::logic_error("Unknown test type");
}

bool numeric(ScalarType type) {
    return type != ScalarType::BOOL;
}

ScalarType promoted(ScalarType left, ScalarType right) {
    return left == ScalarType::DOUBLE || right == ScalarType::DOUBLE
        ? ScalarType::DOUBLE : ScalarType::INT64;
}

void expectTypeError(const StrategyGraph& graph, NodeId node, const std::string& reason) {
    try {
        (void)GraphCompiler::analyzeTypes(graph);
        FAIL() << "Expected a type error";
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find("Node " + std::to_string(node.value()) + ":"), std::string::npos);
        EXPECT_NE(message.find(reason), std::string::npos);
    }
}

} // namespace

TEST(ScalarTypeTest, DerivesTypeFromEachScalarAlternative) {
    EXPECT_EQ(scalarTypeOf(ScalarValue{0.0}), ScalarType::DOUBLE);
    EXPECT_EQ(scalarTypeOf(ScalarValue{std::int64_t{0}}), ScalarType::INT64);
    EXPECT_EQ(scalarTypeOf(ScalarValue{true}), ScalarType::BOOL);
    EXPECT_EQ(scalarTypeOf(ScalarValue{false}), ScalarType::BOOL);
}

TEST(GraphCompilerTest, EmptyGraphProducesEmptyTypeVector) {
    const StrategyGraph graph;
    EXPECT_TRUE(GraphCompiler::analyzeTypes(graph).empty());
}

TEST(GraphCompilerTest, InfersConstantsAndParametersWithoutOutput) {
    StrategyGraph graph;
    std::vector<ScalarType> expected;
    for (auto type : scalar_types) {
        (void)graph.add(ConstantNode{valueFor(type)});
        expected.push_back(type);
        const auto parameter = graph.addParameter({"p" + std::to_string(expected.size()), valueFor(type)});
        (void)graph.add(ParameterNode{parameter});
        expected.push_back(type);
    }
    EXPECT_EQ(GraphCompiler::analyzeTypes(graph), expected);
    EXPECT_FALSE(graph.outputDefinition());
}

TEST(GraphCompilerTest, AllMarketDataFieldsIncludingVolumeAreDouble) {
    StrategyGraph graph;
    for (auto field : {MarketDataField::OPEN, MarketDataField::HIGH,
                       MarketDataField::LOW, MarketDataField::CLOSE, MarketDataField::VOLUME}) {
        (void)graph.add(MarketDataNode{InstrumentId{"UNRESOLVED"}, field});
    }
    EXPECT_EQ(GraphCompiler::analyzeTypes(graph), std::vector<ScalarType>(5, ScalarType::DOUBLE));
}

template<typename T>
class ArithmeticTypeTest : public ::testing::Test {};
using ArithmeticNodes = ::testing::Types<AddNode, SubtractNode, MultiplyNode, DivideNode>;
TYPED_TEST_SUITE(ArithmeticTypeTest, ArithmeticNodes);

TYPED_TEST(ArithmeticTypeTest, ChecksEveryOrderedOperandTypeCombination) {
    for (auto left_type : scalar_types) {
        for (auto right_type : scalar_types) {
            SCOPED_TRACE(::testing::Message() << "left=" << static_cast<int>(left_type)
                                             << ", right=" << static_cast<int>(right_type));
            StrategyGraph graph;
            const auto left = graph.add(ConstantNode{valueFor(left_type)});
            const auto right = graph.add(ConstantNode{valueFor(right_type)});
            const auto result = graph.add(TypeParam{left, right});
            if (numeric(left_type) && numeric(right_type)) {
                const auto expected = std::is_same_v<TypeParam, DivideNode>
                    ? ScalarType::DOUBLE : promoted(left_type, right_type);
                EXPECT_EQ(GraphCompiler::analyzeTypes(graph),
                          (std::vector{left_type, right_type, expected}));
            } else {
                expectTypeError(graph, result, "requires numeric operands");
            }
        }
    }
}

TEST(GraphCompilerTest, ChecksAllComparisonOperatorsAndOrderedTypeCombinations) {
    for (auto operation : comparison_ops) {
        for (auto left_type : scalar_types) {
            for (auto right_type : scalar_types) {
                SCOPED_TRACE(::testing::Message() << "op=" << static_cast<int>(operation)
                    << ", left=" << static_cast<int>(left_type) << ", right=" << static_cast<int>(right_type));
                StrategyGraph graph;
                const auto left = graph.add(ConstantNode{valueFor(left_type)});
                const auto right = graph.add(ConstantNode{valueFor(right_type)});
                const auto result = graph.add(CompareNode{operation, left, right});
                const bool valid_bool = left_type == ScalarType::BOOL && right_type == ScalarType::BOOL &&
                    (operation == ComparisonOperator::EQUAL || operation == ComparisonOperator::NOT_EQUAL);
                if ((numeric(left_type) && numeric(right_type)) || valid_bool) {
                    EXPECT_EQ(GraphCompiler::analyzeTypes(graph).at(result.value()), ScalarType::BOOL);
                } else {
                    expectTypeError(graph, result, "CompareNode");
                }
            }
        }
    }
}

template<typename T>
class LogicalTypeTest : public ::testing::Test {};
using LogicalNodes = ::testing::Types<AndNode, OrNode>;
TYPED_TEST_SUITE(LogicalTypeTest, LogicalNodes);

TYPED_TEST(LogicalTypeTest, OnlyAcceptsTwoBooleanInputs) {
    for (auto left_type : scalar_types) {
        for (auto right_type : scalar_types) {
            StrategyGraph graph;
            const auto left = graph.add(ConstantNode{valueFor(left_type)});
            const auto right = graph.add(ConstantNode{valueFor(right_type)});
            const auto result = graph.add(TypeParam{left, right});
            if (left_type == ScalarType::BOOL && right_type == ScalarType::BOOL) {
                EXPECT_EQ(GraphCompiler::analyzeTypes(graph).at(result.value()), ScalarType::BOOL);
            } else {
                expectTypeError(graph, result, "requires BOOL operands");
            }
        }
    }
}

TEST(GraphCompilerTest, NotRequiresBooleanInput) {
    for (auto type : scalar_types) {
        StrategyGraph graph;
        const auto input = graph.add(ConstantNode{valueFor(type)});
        const auto result = graph.add(NotNode{input});
        if (type == ScalarType::BOOL) {
            EXPECT_EQ(GraphCompiler::analyzeTypes(graph).at(result.value()), ScalarType::BOOL);
        } else {
            expectTypeError(graph, result, "NotNode");
        }
    }
}

TEST(GraphCompilerTest, WhereChecksConditionAndEveryOrderedBranchCombination) {
    for (auto condition_type : scalar_types) {
        for (auto yes_type : scalar_types) {
            for (auto no_type : scalar_types) {
                SCOPED_TRACE(::testing::Message() << "condition=" << static_cast<int>(condition_type)
                    << ", yes=" << static_cast<int>(yes_type) << ", no=" << static_cast<int>(no_type));
                StrategyGraph graph;
                const auto condition = graph.add(ConstantNode{valueFor(condition_type)});
                const auto yes = graph.add(ConstantNode{valueFor(yes_type)});
                const auto no = graph.add(ConstantNode{valueFor(no_type)});
                const auto result = graph.add(WhereNode{condition, yes, no});
                if (condition_type != ScalarType::BOOL) {
                    expectTypeError(graph, result, "BOOL condition");
                } else if (yes_type == no_type || (numeric(yes_type) && numeric(no_type))) {
                    const auto expected = yes_type == no_type ? yes_type : promoted(yes_type, no_type);
                    EXPECT_EQ(GraphCompiler::analyzeTypes(graph).at(result.value()), expected);
                } else {
                    expectTypeError(graph, result, "branches");
                }
            }
        }
    }
}

TEST(GraphCompilerTest, TargetsMustBeNumericForBothTargetKinds) {
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto type : scalar_types) {
            StrategyGraph graph;
            const auto valid_first = graph.add(ConstantNode{0.0});
            const auto target = graph.add(ConstantNode{valueFor(type)});
            graph.setOutputDefinition({kind,
                {{InstrumentId{"A"}, valid_first}, {InstrumentId{"B"}, target}}, std::nullopt});
            if (numeric(type)) {
                EXPECT_EQ(GraphCompiler::analyzeTypes(graph).at(target.value()), type);
            } else {
                expectTypeError(graph, target, "Output target");
            }
        }
    }
}

TEST(GraphCompilerTest, EmissionConditionMustBeBooleanForBothKindsAndModes) {
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto mode : {EmissionMode::ON_CHANGE, EmissionMode::EVERY_BAR}) {
            for (auto type : scalar_types) {
                StrategyGraph graph;
                const auto target = graph.add(ConstantNode{1.0});
                const auto condition = graph.add(ConstantNode{valueFor(type)});
                graph.setOutputDefinition({kind, {{InstrumentId{"A"}, target}}, condition, mode});
                if (type == ScalarType::BOOL) {
                    EXPECT_EQ(GraphCompiler::analyzeTypes(graph).size(), 2u);
                } else {
                    expectTypeError(graph, condition, "Output emission condition");
                }
            }
        }
    }
}

TEST(GraphCompilerTest, RejectsInvalidUnusedNodesDespiteValidOutput) {
    StrategyGraph graph;
    const auto number = graph.add(ConstantNode{1.0});
    const auto invalid = graph.add(NotNode{number});
    graph.setOutputDefinition({TargetKind::WEIGHTS, {{InstrumentId{"A"}, number}}, std::nullopt});
    expectTypeError(graph, invalid, "NotNode");
}

TEST(GraphCompilerTest, CompleteGraphHasRepeatableTypesAndRemainsUnchanged) {
    StrategyGraph graph;
    const auto parameter = graph.addParameter({"threshold", std::int64_t{100}});
    const auto close = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto threshold = graph.add(ParameterNode{parameter});
    const auto signal = graph.add(CompareNode{ComparisonOperator::GREATER, close, threshold});
    const auto yes = graph.add(ConstantNode{1.0});
    const auto no = graph.add(ConstantNode{std::int64_t{0}});
    const auto target = graph.add(WhereNode{signal, yes, no});
    graph.setOutputDefinition({TargetKind::WEIGHTS, {{InstrumentId{"AAPL"}, target}}, signal});
    const std::vector expected{ScalarType::DOUBLE, ScalarType::INT64, ScalarType::BOOL,
                               ScalarType::DOUBLE, ScalarType::INT64, ScalarType::DOUBLE};
    const auto* node_storage = graph.nodes().data();
    const auto* parameter_storage = graph.parameters().data();
    EXPECT_EQ(GraphCompiler::analyzeTypes(graph), expected);
    EXPECT_EQ(GraphCompiler::analyzeTypes(graph), expected);
    EXPECT_EQ(graph.nodes().data(), node_storage);
    EXPECT_EQ(graph.parameters().data(), parameter_storage);
    EXPECT_EQ(graph.size(), expected.size());
    ASSERT_EQ(graph.parameters().size(), 1u);
    EXPECT_EQ(graph.parameter(parameter).default_value, ScalarValue{std::int64_t{100}});
    ASSERT_TRUE(graph.outputDefinition());
    EXPECT_EQ(graph.outputDefinition()->targets.front().value, target);
    EXPECT_EQ(graph.outputDefinition()->emit_when, signal);
}

TEST(GraphCompilerTest, FailedAnalysisPreservesGraphAndCanBeRepeated) {
    StrategyGraph graph;
    const auto flag = graph.add(ConstantNode{true});
    const auto number = graph.add(ConstantNode{1.0});
    const auto invalid = graph.add(AddNode{flag, number});
    const auto* storage = graph.nodes().data();
    expectTypeError(graph, invalid, "AddNode");
    expectTypeError(graph, invalid, "AddNode");
    EXPECT_EQ(graph.nodes().data(), storage);
    EXPECT_EQ(graph.size(), 3u);
    EXPECT_EQ(std::get<AddNode>(graph.node(invalid)).left, flag);
    EXPECT_FALSE(graph.outputDefinition());
    EXPECT_TRUE(graph.parameters().empty());
    EXPECT_EQ(graph.add(ConstantNode{2.0}), NodeId{3});
}

TEST(GraphCompilerTest, DoesNotEvaluateDivisionByZeroOrIntegerOverflow) {
    StrategyGraph graph;
    const auto max = graph.add(ConstantNode{std::numeric_limits<std::int64_t>::max()});
    const auto zero = graph.add(ConstantNode{std::int64_t{0}});
    const auto sum = graph.add(AddNode{max, max});
    const auto quotient = graph.add(DivideNode{max, zero});
    const auto types = GraphCompiler::analyzeTypes(graph);
    EXPECT_EQ(types.at(sum.value()), ScalarType::INT64);
    EXPECT_EQ(types.at(quotient.value()), ScalarType::DOUBLE);
}
