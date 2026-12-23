#include "backtesting/batch/batch_config.hpp"

#include <gtest/gtest.h>
#include <limits>
#include <stdexcept>

TEST(BatchConfigTest, DefaultsToAutomaticBackendAndWorkerSelection) {
    const BatchConfig config;
    EXPECT_EQ(config.backend, BatchBackend::AUTO);
    EXPECT_FALSE(config.max_workers.has_value());
}

TEST(BatchConfigTest, AutomaticWorkersAreLimitedByCandidatesAndHardware) {
    EXPECT_EQ(resolveWorkerCount({}, 10, 4), 4u);
    EXPECT_EQ(resolveWorkerCount({}, 2, 8), 2u);
    EXPECT_EQ(resolveWorkerCount({}, 1, 8), 1u);
}

TEST(BatchConfigTest, UnknownHardwareConcurrencyFallsBackToOne) {
    EXPECT_EQ(resolveWorkerCount({}, 10, 0), 1u);
    EXPECT_EQ(resolveWorkerCount({}, 1, 0), 1u);
}

TEST(BatchConfigTest, ExplicitWorkersOverrideHardwareAndRemainLimitedByCandidates) {
    const BatchConfig config{BatchBackend::NATIVE, 8};
    EXPECT_EQ(resolveWorkerCount(config, 10, 2), 8u);
    EXPECT_EQ(resolveWorkerCount(config, 3, 32), 3u);
    EXPECT_EQ(resolveWorkerCount(config, 10, 0), 8u);
    EXPECT_EQ(resolveWorkerCount({BatchBackend::PROCESS, 1}, 10, 8), 1u);
}

TEST(BatchConfigTest, EmptyBatchesNeedNoWorkersForEveryValidBackend) {
    for (const auto backend : {BatchBackend::AUTO, BatchBackend::NATIVE, BatchBackend::PROCESS}) {
        EXPECT_EQ(resolveWorkerCount({backend, std::nullopt}, 0, 0), 0u);
        EXPECT_EQ(resolveWorkerCount({backend, 8}, 0, 16), 0u);
    }
}

TEST(BatchConfigTest, RejectsZeroWorkerLimitIncludingEmptyBatches) {
    const BatchConfig config{BatchBackend::AUTO, 0};
    EXPECT_THROW((void)resolveWorkerCount(config, 10, 8), std::invalid_argument);
    EXPECT_THROW((void)resolveWorkerCount(config, 0, 8), std::invalid_argument);
}

TEST(BatchConfigTest, RejectsUnknownBackendIncludingEmptyBatches) {
    const BatchConfig config{static_cast<BatchBackend>(99), std::nullopt};
    EXPECT_THROW((void)resolveWorkerCount(config, 10, 8), std::invalid_argument);
    EXPECT_THROW((void)resolveWorkerCount(config, 0, 8), std::invalid_argument);
}

TEST(BatchConfigTest, LargeLimitsDoNotOverflow) {
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    EXPECT_EQ(resolveWorkerCount({BatchBackend::AUTO, maximum}, maximum, 0), maximum);
    EXPECT_EQ(resolveWorkerCount({}, maximum, maximum), maximum);
}
