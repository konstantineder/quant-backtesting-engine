#include "strategy/dsl/graph_builder.hpp"

#include <gtest/gtest.h>
#include <array>
#include <stdexcept>
#include <type_traits>
#include <utility>

using namespace strategy::dsl;

static_assert(!std::is_default_constructible_v<Expression>);
static_assert(!std::is_convertible_v<Expression, bool>);
static_assert(!std::is_copy_constructible_v<GraphBuilder>);
static_assert(!std::is_constructible_v<detail::ScalarLiteral, unsigned>);
static_assert(!std::is_constructible_v<detail::ScalarLiteral, long double>);

TEST(GraphBuilderTest, SourcesPreserveTypesAndParameterDefinition) {
    GraphBuilder builder;
    const std::array<ScalarValue, 3> values{2.0, std::int64_t{7}, true};
    for (const auto& value : values) {
        const auto expression = builder.constant(value);
        EXPECT_EQ(std::get<ConstantNode>(builder.graph().node(expression.nodeId())).value, value);
    }
    const auto price = builder.close(InstrumentId{"AAPL"});
    const auto& market = std::get<MarketDataNode>(builder.graph().node(price.nodeId()));
    EXPECT_EQ(market.instrument, InstrumentId{"AAPL"});
    EXPECT_EQ(market.field, MarketDataField::CLOSE);
    const auto parameter = builder.parameter({"threshold", 100.0});
    const auto id = std::get<ParameterNode>(builder.graph().node(parameter.nodeId())).parameter;
    EXPECT_EQ(builder.graph().parameter(id).name, "threshold");
    EXPECT_EQ(builder.graph().parameter(id).default_value, ScalarValue{100.0});
    const auto size = builder.graph().size();
    EXPECT_THROW((void)builder.parameter({"threshold", 5.0}), std::invalid_argument);
    EXPECT_EQ(builder.graph().size(), size);
    const GraphBuilder& view = builder;
    EXPECT_EQ(&builder.graph(), &view.graph());
}

TEST(GraphBuilderTest, ExpressionsRemainUsableAfterBuilderDestructionAndNodeReallocation) {
    const auto expressions = [] {
        GraphBuilder builder;
        const auto first = builder.constant(1.0);
        const auto second = builder.constant(2.0);
        for (int i = 0; i < 1000; ++i) (void)builder.constant(std::int64_t{i});
        return std::pair{first, second};
    }();
    EXPECT_EQ(expressions.first.nodeId(), NodeId{0});
    EXPECT_EQ(expressions.second.nodeId(), NodeId{1});
    const auto sum = expressions.first + expressions.second;
    EXPECT_EQ(sum.nodeId(), NodeId{1002});
    EXPECT_NO_THROW((void)(sum * 2.0));
}

TEST(GraphBuilderTest, MovePreservesGraphIdentityAndExistingExpressions) {
    GraphBuilder original;
    const auto first = original.constant(1.0);
    GraphBuilder moved{std::move(original)};
    const auto sum = first + moved.constant(2.0);
    EXPECT_EQ(std::get<AddNode>(moved.graph().node(sum.nodeId())).left, first.nodeId());
    EXPECT_THROW((void)original.graph(), std::logic_error);
    GraphBuilder assigned;
    const auto detached = assigned.constant(5.0);
    assigned = std::move(moved);
    EXPECT_NO_THROW((void)(first + assigned.constant(3.0)));
    EXPECT_NO_THROW((void)(detached + 1.0));
    EXPECT_THROW((void)(detached + first), std::invalid_argument);
}
