#include "strategy/graph/parameter_set.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(std::is_same_v<decltype(std::declval<ParameterSet&>().value(ParameterId{0})),
                             const ScalarValue&>);
static_assert(std::is_same_v<decltype(std::declval<ParameterSet&>().values()),
                             std::span<const ScalarValue>>);
static_assert(std::is_copy_constructible_v<ParameterSet>);
static_assert(std::is_move_constructible_v<ParameterSet>);

namespace {

const std::array<ParameterDefinition, 3> default_definitions{{
    {"leverage", 1.0},
    {"window", std::int64_t{20}},
    {"enabled", true}
}};

CompiledStrategyGraph makeParameterPlan(
    std::span<const ParameterDefinition> definitions = default_definitions
) {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}}, registry};
    StrategyGraph graph;
    for (const auto& definition : definitions) {
        const auto parameter = graph.addParameter(definition);
        (void)graph.add(ParameterNode{parameter});
    }
    const auto target = graph.add(ConstantNode{1.0});
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, target}}, std::nullopt});
    return GraphCompiler::compile(graph, universe);
}

std::vector<ScalarValue> defaultValues() {
    return {1.0, std::int64_t{20}, true};
}

void expectOverrideError(const CompiledStrategyGraph& graph,
                         std::span<const ParameterOverride> overrides,
                         const std::string& parameter, const std::string& reason) {
    try {
        const ParameterSet values{graph, overrides};
        FAIL() << "Expected an invalid parameter override";
    } catch (const std::invalid_argument& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find(parameter), std::string::npos);
        EXPECT_NE(message.find(reason), std::string::npos);
    }
}

class ParameterSetTest : public ::testing::Test {
protected:
    const CompiledStrategyGraph graph = makeParameterPlan();
};

} // namespace

TEST_F(ParameterSetTest, DefaultsPreserveAllTypesAndParameterIdOrder) {
    const ParameterSet parameters{graph};
    ASSERT_EQ(parameters.values().size(), 3u);
    EXPECT_EQ(std::vector(parameters.values().begin(), parameters.values().end()), defaultValues());
    EXPECT_DOUBLE_EQ(std::get<double>(parameters.value(ParameterId{0})), 1.0);
    EXPECT_EQ(std::get<std::int64_t>(parameters.value(ParameterId{1})), 20);
    EXPECT_TRUE(std::get<bool>(parameters.value(ParameterId{2})));
    EXPECT_EQ(&parameters.value(ParameterId{1}), &parameters.values()[1]);
}

TEST_F(ParameterSetTest, SingleOverrideLeavesOtherDefaultsUnchanged) {
    const std::array overrides{ParameterOverride{"window", std::int64_t{50}}};
    const ParameterSet parameters{graph, overrides};
    EXPECT_EQ(parameters.value(ParameterId{0}), ScalarValue{1.0});
    EXPECT_EQ(parameters.value(ParameterId{1}), ScalarValue{std::int64_t{50}});
    EXPECT_EQ(parameters.value(ParameterId{2}), ScalarValue{true});
}

TEST_F(ParameterSetTest, OverridesInAnyOrderRetainParameterIdOrder) {
    std::array overrides{
        ParameterOverride{"enabled", false},
        ParameterOverride{"window", std::int64_t{50}},
        ParameterOverride{"leverage", 0.5}
    };
    const ParameterSet reverse_order{graph, overrides};
    std::swap(overrides[0], overrides[2]);
    const ParameterSet forward_order{graph, overrides};
    const std::vector<ScalarValue> expected{0.5, std::int64_t{50}, false};
    EXPECT_EQ(std::vector(reverse_order.values().begin(), reverse_order.values().end()), expected);
    EXPECT_EQ(std::vector(forward_order.values().begin(), forward_order.values().end()), expected);
}

TEST_F(ParameterSetTest, RejectsUnknownNamesIncludingCaseAndWhitespaceDifferences) {
    for (const auto* name : {"unknown", "Window", "window ", ""}) {
        const std::array overrides{ParameterOverride{name, std::int64_t{50}}};
        expectOverrideError(graph, overrides, name, "Unknown");
    }
}

TEST_F(ParameterSetTest, RejectsDuplicateOverridesEvenWhenValuesMatch) {
    for (auto second_value : {std::int64_t{50}, std::int64_t{100}}) {
        const std::array overrides{
            ParameterOverride{"window", std::int64_t{50}},
            ParameterOverride{"enabled", false},
            ParameterOverride{"window", second_value}
        };
        expectOverrideError(graph, overrides, "window", "Duplicate");
    }
}

TEST_F(ParameterSetTest, ChecksEveryDefaultAndOverrideTypeCombinationWithoutConversion) {
    const std::array<ScalarValue, 3> replacements{2.0, std::int64_t{2}, false};
    for (std::size_t definition = 0; definition < default_definitions.size(); ++definition) {
        for (std::size_t replacement = 0; replacement < replacements.size(); ++replacement) {
            SCOPED_TRACE(::testing::Message() << "default=" << definition << ", override=" << replacement);
            const std::array overrides{ParameterOverride{
                default_definitions[definition].name, replacements[replacement]}};
            if (definition == replacement) {
                const ParameterSet parameters{graph, overrides};
                EXPECT_EQ(parameters.value(ParameterId{definition}), replacements[replacement]);
            } else {
                expectOverrideError(graph, overrides, default_definitions[definition].name, "type");
            }
        }
    }
}

TEST_F(ParameterSetTest, RejectsNaNAndBothInfinities) {
    for (double invalid : {std::numeric_limits<double>::quiet_NaN(),
                           std::numeric_limits<double>::infinity(),
                           -std::numeric_limits<double>::infinity()}) {
        const std::array overrides{ParameterOverride{"leverage", invalid}};
        expectOverrideError(graph, overrides, "leverage", "finite");
    }
}

TEST_F(ParameterSetTest, AcceptsFiniteNumericBoundariesWithoutDomainRestrictions) {
    for (double number : {0.0, -0.0, std::numeric_limits<double>::lowest(),
                          std::numeric_limits<double>::max(),
                          std::numeric_limits<double>::denorm_min()}) {
        const std::array overrides{ParameterOverride{"leverage", number}};
        const ParameterSet parameters{graph, overrides};
        EXPECT_EQ(parameters.value(ParameterId{0}), ScalarValue{number});
    }
    // Indicator-specific domain rules (e.g. positive windows) are separate.
    for (auto number : {std::int64_t{0}, std::numeric_limits<std::int64_t>::min(),
                        std::numeric_limits<std::int64_t>::max()}) {
        const std::array overrides{ParameterOverride{"window", number}};
        const ParameterSet parameters{graph, overrides};
        EXPECT_EQ(parameters.value(ParameterId{1}), ScalarValue{number});
    }
}

TEST_F(ParameterSetTest, InvalidIdsThrowWithoutChangingResolvedValues) {
    const ParameterSet parameters{graph};
    const auto* storage = parameters.values().data();
    for (auto invalid : {std::size_t{3}, std::size_t{4}, std::numeric_limits<std::size_t>::max()}) {
        EXPECT_THROW((void)parameters.value(ParameterId{invalid}), std::out_of_range);
    }
    EXPECT_EQ(parameters.values().data(), storage);
    EXPECT_EQ(std::vector(parameters.values().begin(), parameters.values().end()), defaultValues());
}

TEST(ParameterSetEmptyTest, EmptyDefinitionsAndOverridesProduceEmptySet) {
    const auto graph = makeParameterPlan({});
    const ParameterSet parameters{graph};
    EXPECT_TRUE(parameters.values().empty());
    EXPECT_THROW((void)parameters.value(ParameterId{0}), std::out_of_range);
}

TEST(ParameterSetEmptyTest, OverridesForParameterlessGraphAreUnknown) {
    const auto graph = makeParameterPlan({});
    const std::array overrides{ParameterOverride{"window", std::int64_t{20}}};
    expectOverrideError(graph, overrides, "window", "Unknown");
}

TEST_F(ParameterSetTest, IndependentSetsShareNoMutableValuesOrPlanChanges) {
    const std::array overrides{ParameterOverride{"window", std::int64_t{50}}};
    const ParameterSet first{graph, overrides};
    const ParameterSet second{graph};
    EXPECT_NE(first.values().data(), second.values().data());
    EXPECT_EQ(first.value(ParameterId{1}), ScalarValue{std::int64_t{50}});
    EXPECT_EQ(second.value(ParameterId{1}), ScalarValue{std::int64_t{20}});
    for (std::size_t i = 0; i < default_definitions.size(); ++i) {
        EXPECT_EQ(graph.parameters()[i].name, default_definitions[i].name);
        EXPECT_EQ(graph.parameters()[i].default_value, default_definitions[i].default_value);
    }
    EXPECT_EQ(graph.types()[1], ScalarType::INT64);
}

TEST_F(ParameterSetTest, ChangingCallerOverridesDoesNotChangeResolvedSet) {
    std::vector<ParameterOverride> overrides{{"window", std::int64_t{50}}};
    const ParameterSet parameters{graph, overrides};
    overrides[0].name = "changed";
    overrides[0].value = false;
    overrides.clear();
    EXPECT_EQ(parameters.value(ParameterId{1}), ScalarValue{std::int64_t{50}});
}

TEST(ParameterSetOwnershipTest, SetOutlivesCompiledGraphAndOverrideStorage) {
    const auto parameters = [] {
        const auto graph = makeParameterPlan();
        const std::array overrides{
            ParameterOverride{"window", std::int64_t{75}},
            ParameterOverride{"enabled", false}
        };
        return ParameterSet{graph, overrides};
    }();
    const std::vector<ScalarValue> expected{1.0, std::int64_t{75}, false};
    EXPECT_EQ(std::vector(parameters.values().begin(), parameters.values().end()), expected);
}

TEST_F(ParameterSetTest, InvalidConstructionLeavesPlanAndExistingSetUnchanged) {
    const ParameterSet existing{graph};
    const auto* plan_storage = graph.parameters().data();
    const std::array overrides{
        ParameterOverride{"window", std::int64_t{50}},
        ParameterOverride{"leverage", false}
    };
    expectOverrideError(graph, overrides, "leverage", "type");
    EXPECT_EQ(graph.parameters().data(), plan_storage);
    EXPECT_EQ(graph.parameters()[1].default_value, ScalarValue{std::int64_t{20}});
    EXPECT_EQ(existing.value(ParameterId{1}), ScalarValue{std::int64_t{20}});
    const ParameterSet retry{graph};
    EXPECT_EQ(std::vector(retry.values().begin(), retry.values().end()), defaultValues());
}

TEST_F(ParameterSetTest, CopiesOwnIndependentValuesAndCanBeMoved) {
    const std::array overrides{ParameterOverride{"window", std::int64_t{50}}};
    const ParameterSet original{graph, overrides};
    auto copy = original;
    EXPECT_NE(original.values().data(), copy.values().data());
    auto moved = std::move(copy);
    EXPECT_EQ(moved.value(ParameterId{1}), ScalarValue{std::int64_t{50}});
    moved = ParameterSet{graph};
    EXPECT_EQ(original.value(ParameterId{1}), ScalarValue{std::int64_t{50}});
    EXPECT_EQ(moved.value(ParameterId{1}), ScalarValue{std::int64_t{20}});
}
