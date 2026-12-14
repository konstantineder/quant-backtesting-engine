#include "strategy/graph/compiled_strategy_graph.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(!std::is_default_constructible_v<CompiledStrategyGraph>);
static_assert(std::is_copy_constructible_v<CompiledStrategyGraph>);
static_assert(std::is_move_constructible_v<CompiledStrategyGraph>);
static_assert(std::is_same_v<decltype(std::declval<CompiledStrategyGraph&>().nodes()),
                             std::span<const CompiledNode>>);
static_assert(std::is_same_v<decltype(std::declval<CompiledStrategyGraph&>().types()),
                             std::span<const ScalarType>>);
static_assert(std::is_same_v<decltype(std::declval<CompiledStrategyGraph&>().parameters()),
                             std::span<const ParameterDefinition>>);
static_assert(std::is_same_v<decltype(std::declval<CompiledStrategyGraph&>().output()),
                             const CompiledGraphOutput&>);
static_assert(std::is_same_v<decltype(std::declval<CompiledStrategyGraph&>().instrumentIds()),
                             std::span<const InstrumentId>>);

namespace {

InstrumentRegistry makeGraphRegistry() {
    InstrumentRegistry registry;
    for (const auto* id : {"AAPL", "MSFT", "OUTSIDE"}) {
        registry.registerInstrument(Equity{id, id});
    }
    return registry;
}

struct SampleGraph {
    StrategyGraph graph;
    const ParameterId threshold = graph.addParameter({"threshold", std::int64_t{100}});
    const NodeId price = graph.add(MarketDataNode{InstrumentId{"MSFT"}, MarketDataField::CLOSE});
    const NodeId parameter = graph.add(ParameterNode{threshold});
    const NodeId zero = graph.add(ConstantNode{std::int64_t{0}});
    const NodeId one = graph.add(ConstantNode{1.0});
    const NodeId flag = graph.add(ConstantNode{true});
    const NodeId sum = graph.add(AddNode{price, parameter});
    const NodeId difference = graph.add(SubtractNode{sum, price});
    const NodeId product = graph.add(MultiplyNode{difference, one});
    const NodeId ratio = graph.add(DivideNode{product, one});
    const NodeId comparison = graph.add(CompareNode{ComparisonOperator::GREATER, ratio, parameter});
    const NodeId conjunction = graph.add(AndNode{comparison, flag});
    const NodeId disjunction = graph.add(OrNode{comparison, flag});
    const NodeId negation = graph.add(NotNode{conjunction});
    const NodeId target = graph.add(WhereNode{disjunction, ratio, zero});
    const NodeId volume = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::VOLUME});

    SampleGraph() {
        graph.setOutputDefinition({TargetKind::WEIGHTS,
            {{InstrumentId{"MSFT"}, target}, {InstrumentId{"AAPL"}, zero}},
            negation, EmissionMode::ON_CHANGE});
    }
};

void expectNodesPreserved(const StrategyGraph& source, const CompiledStrategyGraph& plan,
                          const InstrumentUniverse& universe) {
    ASSERT_EQ(source.size(), plan.nodes().size());
    for (std::size_t offset = 0; offset < source.size(); ++offset) {
        SCOPED_TRACE(offset);
        std::visit([&](const auto& original) {
            using T = std::decay_t<decltype(original)>;
            if constexpr (std::is_same_v<T, MarketDataNode>) {
                const auto* compiled = std::get_if<CompiledMarketDataNode>(&plan.nodes()[offset]);
                ASSERT_NE(compiled, nullptr);
                EXPECT_EQ(compiled->instrument, universe.index(original.instrument));
                EXPECT_EQ(compiled->field, original.field);
            } else if constexpr (isTimeSeriesNode<T>) {
                if constexpr (std::is_same_v<T, LagNode>) {
                    const auto& compiled = std::get<CompiledLagNode>(plan.nodes()[offset]);
                    EXPECT_EQ(compiled.input, original.input);
                    EXPECT_EQ(compiled.periods, original.periods);
                } else if constexpr (std::is_same_v<T, SMANode>) {
                    const auto& compiled = std::get<CompiledSMANode>(plan.nodes()[offset]);
                    EXPECT_EQ(compiled.input, original.input);
                    EXPECT_EQ(compiled.window, original.window);
                } else if constexpr (std::is_same_v<T, EMANode>) {
                    const auto& compiled = std::get<CompiledEMANode>(plan.nodes()[offset]);
                    EXPECT_EQ(compiled.input, original.input);
                    EXPECT_EQ(compiled.period, original.period);
                    EXPECT_EQ(compiled.smoothing_factor, original.smoothing_factor);
                } else {
                    const auto& compiled = std::get<CompiledRollingStdNode>(plan.nodes()[offset]);
                    EXPECT_EQ(compiled.input, original.input);
                    EXPECT_EQ(compiled.window, original.window);
                    EXPECT_EQ(compiled.ddof, original.ddof);
                }
            } else {
                const auto* compiled = std::get_if<T>(&plan.nodes()[offset]);
                ASSERT_NE(compiled, nullptr);
                if constexpr (std::is_same_v<T, ConstantNode>) {
                    EXPECT_EQ(compiled->value, original.value);
                } else if constexpr (std::is_same_v<T, ParameterNode>) {
                    EXPECT_EQ(compiled->parameter, original.parameter);
                } else if constexpr (std::is_same_v<T, NotNode>) {
                    EXPECT_EQ(compiled->input, original.input);
                } else if constexpr (std::is_same_v<T, WhereNode>) {
                    EXPECT_EQ(compiled->condition, original.condition);
                    EXPECT_EQ(compiled->when_true, original.when_true);
                    EXPECT_EQ(compiled->when_false, original.when_false);
                } else {
                    EXPECT_EQ(compiled->left, original.left);
                    EXPECT_EQ(compiled->right, original.right);
                    if constexpr (std::is_same_v<T, CompareNode>) {
                        EXPECT_EQ(compiled->operation, original.operation);
                    }
                }
            }
        }, source.nodes()[offset]);
    }
}

template<typename Exception>
void expectCompileError(const StrategyGraph& graph, const InstrumentUniverse& universe,
                        const std::string& context, const std::string& detail) {
    try {
        (void)GraphCompiler::compile(graph, universe);
        FAIL() << "Expected compiler error";
    } catch (const Exception& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find(context), std::string::npos);
        EXPECT_NE(message.find(detail), std::string::npos);
    }
}

class GraphCompilationTest : public ::testing::Test {
protected:
    const InstrumentRegistry registry = makeGraphRegistry();
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}, InstrumentId{"MSFT"}}, registry};
    SampleGraph sample;
};

} // namespace

TEST_F(GraphCompilationTest, PreservesEveryNodeTypeDependencyAndScalarType) {
    const auto plan = GraphCompiler::compile(sample.graph, universe);
    expectNodesPreserved(sample.graph, plan, universe);
    const auto expected_types = GraphCompiler::analyzeTypes(sample.graph);
    EXPECT_EQ(std::vector(plan.types().begin(), plan.types().end()), expected_types);
    ASSERT_EQ(plan.parameters().size(), 1u);
    EXPECT_EQ(plan.parameters()[0].name, "threshold");
    EXPECT_EQ(plan.parameters()[0].default_value, ScalarValue{std::int64_t{100}});
}

TEST_F(GraphCompilationTest, ResolvesMarketDataAndReordersOutputToUniverseSlots) {
    const auto plan = GraphCompiler::compile(sample.graph, universe);
    EXPECT_EQ(std::get<CompiledMarketDataNode>(plan.nodes()[sample.price.value()]).instrument,
              InstrumentIndex{1});
    EXPECT_EQ(std::get<CompiledMarketDataNode>(plan.nodes()[sample.volume.value()]).instrument,
              InstrumentIndex{0});
    EXPECT_EQ(plan.output().targets_by_instrument, (std::vector{sample.zero, sample.target}));
    EXPECT_EQ(std::vector(plan.instrumentIds().begin(), plan.instrumentIds().end()), universe.ids());
}

TEST_F(GraphCompilationTest, ResolvesAllMarketDataFields) {
    StrategyGraph graph;
    for (auto field : {MarketDataField::OPEN, MarketDataField::HIGH,
                       MarketDataField::LOW, MarketDataField::CLOSE, MarketDataField::VOLUME}) {
        (void)graph.add(MarketDataNode{InstrumentId{"MSFT"}, field});
    }
    graph.setOutputDefinition({TargetKind::QUANTITIES,
        {{InstrumentId{"AAPL"}, NodeId{0}}, {InstrumentId{"MSFT"}, NodeId{4}}}, std::nullopt});
    const auto plan = GraphCompiler::compile(graph, universe);
    expectNodesPreserved(graph, plan, universe);
}

TEST_F(GraphCompilationTest, PreservesOutputKindsModesAndOptionalCondition) {
    for (auto kind : {TargetKind::WEIGHTS, TargetKind::QUANTITIES}) {
        for (auto mode : {EmissionMode::ON_CHANGE, EmissionMode::EVERY_BAR}) {
            for (bool guarded : {false, true}) {
                const std::optional<NodeId> condition = guarded
                    ? std::optional{sample.negation} : std::nullopt;
                sample.graph.setOutputDefinition({kind,
                    {{InstrumentId{"MSFT"}, sample.target}, {InstrumentId{"AAPL"}, sample.zero}}, condition, mode});
                const auto plan = GraphCompiler::compile(sample.graph, universe);
                EXPECT_EQ(plan.output().target_kind, kind);
                EXPECT_EQ(plan.output().emission_mode, mode);
                EXPECT_EQ(plan.output().emit_when, condition);
                EXPECT_EQ(plan.output().targets_by_instrument, (std::vector{sample.zero, sample.target}));
            }
        }
    }
}

TEST_F(GraphCompilationTest, RequiresOutputEvenForAnEmptyGraph) {
    StrategyGraph graph;
    expectCompileError<std::invalid_argument>(graph, universe, "output", "definition");
    (void)graph.add(ConstantNode{1.0});
    expectCompileError<std::invalid_argument>(graph, universe, "output", "definition");
}

TEST_F(GraphCompilationTest, RejectsIncompleteUniverseCoverageInsteadOfImplicitZeroTarget) {
    sample.graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, sample.zero}}, std::nullopt});
    expectCompileError<std::invalid_argument>(sample.graph, universe, "Missing output target", "MSFT");
    sample.graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"MSFT"}, sample.target}}, std::nullopt});
    expectCompileError<std::invalid_argument>(sample.graph, universe, "Missing output target", "AAPL");
}

TEST_F(GraphCompilationTest, RejectsUnknownAndRegisteredOutsideUniverseOutputInstruments) {
    for (const auto* instrument : {"UNKNOWN", "OUTSIDE"}) {
        sample.graph.setOutputDefinition({TargetKind::QUANTITIES,
            {{InstrumentId{"AAPL"}, sample.zero}, {InstrumentId{instrument}, sample.target}}, std::nullopt});
        expectCompileError<std::out_of_range>(sample.graph, universe, "Output target", instrument);
    }
}

TEST_F(GraphCompilationTest, RejectsUnknownAndRegisteredOutsideUniverseUnusedMarketData) {
    for (const auto* instrument : {"UNKNOWN", "OUTSIDE"}) {
        StrategyGraph graph = sample.graph;
        const auto id = graph.add(MarketDataNode{InstrumentId{instrument}, MarketDataField::OPEN});
        expectCompileError<std::out_of_range>(graph, universe,
            "Node " + std::to_string(id.value()) + ":", instrument);
    }
}

TEST_F(GraphCompilationTest, PropagatesNodeAndOutputTypeErrors) {
    auto graph = sample.graph;
    const auto invalid = graph.add(NotNode{sample.zero});
    expectCompileError<std::invalid_argument>(graph, universe,
        "Node " + std::to_string(invalid.value()) + ":", "NotNode");

    graph = sample.graph;
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, sample.flag}, {InstrumentId{"MSFT"}, sample.target}}, std::nullopt});
    expectCompileError<std::invalid_argument>(graph, universe, "Output target", "numeric");

    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, sample.zero}, {InstrumentId{"MSFT"}, sample.target}}, sample.one});
    expectCompileError<std::invalid_argument>(graph, universe, "emission condition", "BOOL");
}

TEST_F(GraphCompilationTest, RecompilingForDifferentUniverseOrderProducesIndependentMappings) {
    const InstrumentUniverse reversed{{InstrumentId{"MSFT"}, InstrumentId{"AAPL"}}, registry};
    const auto first = GraphCompiler::compile(sample.graph, universe);
    const auto second = GraphCompiler::compile(sample.graph, reversed);
    expectNodesPreserved(sample.graph, first, universe);
    expectNodesPreserved(sample.graph, second, reversed);
    EXPECT_EQ(first.output().targets_by_instrument, (std::vector{sample.zero, sample.target}));
    EXPECT_EQ(second.output().targets_by_instrument, (std::vector{sample.target, sample.zero}));
    EXPECT_EQ(first.instrumentIds()[0], InstrumentId{"AAPL"});
    EXPECT_EQ(second.instrumentIds()[0], InstrumentId{"MSFT"});
    EXPECT_EQ(std::get<MarketDataNode>(sample.graph.node(sample.price)).instrument, InstrumentId{"MSFT"});
}

TEST_F(GraphCompilationTest, RepeatedCompilationIsDeterministicAndLeavesSourceUnchanged) {
    const auto* source_storage = sample.graph.nodes().data();
    const auto first = GraphCompiler::compile(sample.graph, universe);
    const auto second = GraphCompiler::compile(sample.graph, universe);
    expectNodesPreserved(sample.graph, first, universe);
    expectNodesPreserved(sample.graph, second, universe);
    EXPECT_EQ(std::vector(first.types().begin(), first.types().end()),
              std::vector(second.types().begin(), second.types().end()));
    EXPECT_EQ(first.output().targets_by_instrument, second.output().targets_by_instrument);
    EXPECT_EQ(sample.graph.nodes().data(), source_storage);
    EXPECT_EQ(sample.graph.outputDefinition()->targets[0].instrument, InstrumentId{"MSFT"});
    EXPECT_EQ(sample.graph.parameters().size(), 1u);
}

TEST_F(GraphCompilationTest, PlanOwnsSnapshotDespiteSourceReplacement) {
    const auto plan = GraphCompiler::compile(sample.graph, universe);
    const auto original_size = sample.graph.size();
    (void)sample.graph.addParameter({"later", true});
    (void)sample.graph.add(ConstantNode{99.0});
    sample.graph = StrategyGraph{};
    EXPECT_EQ(plan.nodes().size(), original_size);
    ASSERT_EQ(plan.parameters().size(), 1u);
    EXPECT_EQ(plan.parameters()[0].name, "threshold");
    EXPECT_EQ(plan.output().targets_by_instrument, (std::vector{sample.zero, sample.target}));
    EXPECT_EQ(std::get<CompiledMarketDataNode>(plan.nodes()[sample.price.value()]).instrument,
              InstrumentIndex{1});
}

TEST(CompiledStrategyGraphTest, PlanOutlivesGraphUniverseAndRegistry) {
    const auto plan = [] {
        const auto registry = makeGraphRegistry();
        const InstrumentUniverse universe{{InstrumentId{"AAPL"}, InstrumentId{"MSFT"}}, registry};
        const SampleGraph sample;
        return GraphCompiler::compile(sample.graph, universe);
    }();
    EXPECT_EQ(plan.instrumentIds()[0], InstrumentId{"AAPL"});
    EXPECT_EQ(plan.instrumentIds()[1], InstrumentId{"MSFT"});
    EXPECT_EQ(plan.parameters()[0].name, "threshold");
    EXPECT_EQ(plan.parameters()[0].default_value, ScalarValue{std::int64_t{100}});
    const auto price = std::get<CompiledMarketDataNode>(plan.nodes()[0]);
    EXPECT_EQ(price.instrument, InstrumentIndex{1});
    EXPECT_EQ(price.field, MarketDataField::CLOSE);
    EXPECT_EQ(plan.output().targets_by_instrument.size(), 2u);
}

TEST_F(GraphCompilationTest, PlanCanBeCopiedAndMovedWithIndependentStorage) {
    const auto original = GraphCompiler::compile(sample.graph, universe);
    auto copy = original;
    EXPECT_NE(original.nodes().data(), copy.nodes().data());
    EXPECT_NE(original.types().data(), copy.types().data());
    EXPECT_NE(original.parameters().data(), copy.parameters().data());
    EXPECT_NE(original.instrumentIds().data(), copy.instrumentIds().data());
    EXPECT_NE(original.output().targets_by_instrument.data(), copy.output().targets_by_instrument.data());
    const auto moved = std::move(copy);
    expectNodesPreserved(sample.graph, moved, universe);
    EXPECT_EQ(moved.output().targets_by_instrument, original.output().targets_by_instrument);
    EXPECT_EQ(moved.parameters()[0].name, original.parameters()[0].name);
}

TEST_F(GraphCompilationTest, FailedCompilationPreservesSourceAndExistingPlan) {
    const auto plan = GraphCompiler::compile(sample.graph, universe);
    const auto invalid = sample.graph.add(MarketDataNode{InstrumentId{"UNKNOWN"}, MarketDataField::CLOSE});
    const auto* storage = sample.graph.nodes().data();
    expectCompileError<std::out_of_range>(sample.graph, universe, "MarketDataNode", "UNKNOWN");
    EXPECT_EQ(sample.graph.nodes().data(), storage);
    EXPECT_EQ(sample.graph.size(), invalid.value() + 1);
    EXPECT_EQ(plan.nodes().size(), invalid.value());
    EXPECT_EQ(plan.output().targets_by_instrument, (std::vector{sample.zero, sample.target}));
}
