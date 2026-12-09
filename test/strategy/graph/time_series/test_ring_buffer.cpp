#include "strategy/graph/time_series/ring_buffer.hpp"
#include "strategy/graph/scalar_value.hpp"
#include <gtest/gtest.h>
#include <iterator>
#include <vector>

static_assert(std::forward_iterator<RingBuffer<int>::const_iterator>);

TEST(RingBufferTest, EmptyPositiveCapacityAndCheckedAccess) {
    EXPECT_THROW((void)RingBuffer<int>{0}, std::invalid_argument);
    RingBuffer<int> ring{3};
    EXPECT_TRUE(ring.empty());
    EXPECT_FALSE(ring.full());
    EXPECT_EQ(ring.capacity(), 3u);
    EXPECT_EQ(ring.begin(), ring.end());
    EXPECT_THROW((void)ring.oldest(), std::out_of_range);
    EXPECT_THROW((void)ring.newest(), std::out_of_range);
    EXPECT_THROW((void)ring.at(0), std::out_of_range);
}
TEST(RingBufferTest, ChronologicalOrderAcrossManyWraps) {
    RingBuffer<int> ring{3};
    for (int i = 0; i < 100; ++i) {
        ring.push(i);
        EXPECT_EQ(ring.size(), static_cast<std::size_t>(std::min(i + 1, 3)));
        EXPECT_EQ(ring.newest(), i);
        EXPECT_EQ(ring.oldest(), std::max(0, i - 2));
        std::vector<int> expected;
        for (int j = std::max(0, i - 2); j <= i; ++j) expected.push_back(j);
        EXPECT_EQ(std::vector(ring.begin(), ring.end()), expected);
        EXPECT_THROW((void)ring.at(ring.size()), std::out_of_range);
    }
}
TEST(RingBufferTest, CapacityOneAndClearPreserveStorage) {
    RingBuffer<int> ring{1};
    ring.push(1);
    const auto* storage = &ring.oldest();
    ring.push(2);
    EXPECT_EQ(&ring.oldest(), storage);
    EXPECT_EQ(ring.oldest(), 2);
    ring.clear();
    EXPECT_TRUE(ring.empty());
    EXPECT_EQ(ring.capacity(), 1u);
    ring.push(3);
    EXPECT_EQ(&ring.oldest(), storage);
    EXPECT_EQ(ring.newest(), 3);
}
TEST(RingBufferTest, MissingObservationsOccupyPositions) {
    RingBuffer<Observation> ring{2};
    ring.push(1.0);
    ring.push(std::nullopt);
    EXPECT_EQ(ring.oldest(), Observation{1.0});
    EXPECT_FALSE(ring.newest());
    ring.push(3.0);
    EXPECT_FALSE(ring.oldest());
    EXPECT_EQ(ring.newest(), Observation{3.0});
}
TEST(RingBufferTest, CopyOwnsIndependentStorage) {
    RingBuffer<int> original{2}; original.push(1); original.push(2);
    auto copy = original; copy.push(3);
    EXPECT_EQ(original.oldest(), 1);
    EXPECT_EQ(copy.oldest(), 2);
    EXPECT_NE(&copy.oldest(), &original.newest());
}
