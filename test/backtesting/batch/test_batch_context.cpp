#include "backtesting/batch/batch_context.hpp"
#include "batch_test_helpers.hpp"

#include <type_traits>

static_assert(!std::is_constructible_v<BatchContext, HistoricalMarketData&&, const InstrumentUniverse&>);
static_assert(!std::is_constructible_v<BatchContext, const HistoricalMarketData&, InstrumentUniverse&&>);
static_assert(!std::is_constructible_v<BatchContext, const HistoricalMarketData&&, const InstrumentUniverse&>);
static_assert(!std::is_constructible_v<BatchContext, const HistoricalMarketData&, const InstrumentUniverse&&>);
static_assert(std::is_same_v<decltype(std::declval<BatchContext&>().marketData()), const HistoricalMarketData&>);
static_assert(std::is_same_v<decltype(std::declval<BatchContext&>().universe()), const InstrumentUniverse&>);

TEST(BatchContextTest, BorrowsInputsWithoutCopyingAndCanCopyTheView) {
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    const BatchContext context{std::cref(data), std::cref(universe)};
    const auto copy = context;
    EXPECT_EQ(&context.marketData(), &data);
    EXPECT_EQ(&context.universe(), &universe);
    EXPECT_EQ(&copy.marketData(), &data);
    EXPECT_EQ(&copy.universe(), &universe);
    EXPECT_EQ(&context.universe().registry(), &registry);
}

TEST(BatchContextTest, RejectsReorderedInstrumentSlots) {
    const auto data = batch_test::data({"MSFT", "AAPL"});
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(std::vector<std::string>{"AAPL", "MSFT"}, registry);
    EXPECT_THROW((void)(BatchContext{std::cref(data), std::cref(universe)}), std::invalid_argument);
}

TEST(BatchContextTest, RejectsDifferentInstrumentCount) {
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(std::vector<std::string>{"MSFT", "AAPL"}, registry);
    EXPECT_THROW((void)(BatchContext{std::cref(data), std::cref(universe)}), std::invalid_argument);
}
