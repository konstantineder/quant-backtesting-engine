#include "backtesting/batch/batch_config.hpp"
#include <gtest/gtest.h>
#include <stdexcept>
#include <vector>

TEST(BatchBackendTest, NativeAndGraphKindsResolveToNativeIncludingRepeatedKinds) {
    for (const auto& kinds : std::vector<std::vector<StrategyKind>>{
             {StrategyKind::NATIVE}, {StrategyKind::GRAPH},
             {StrategyKind::NATIVE, StrategyKind::GRAPH},
             {StrategyKind::GRAPH, StrategyKind::NATIVE, StrategyKind::GRAPH}}) {
        EXPECT_EQ(resolveBatchBackend(BatchBackend::AUTO, kinds), BatchBackend::NATIVE);
        EXPECT_EQ(resolveBatchBackend(BatchBackend::NATIVE, kinds), BatchBackend::NATIVE);
        EXPECT_THROW((void)resolveBatchBackend(BatchBackend::PROCESS, kinds), std::invalid_argument);
    }
}

TEST(BatchBackendTest, PythonKindsResolveToProcess) {
    const std::vector<StrategyKind> kinds{StrategyKind::PYTHON, StrategyKind::PYTHON};
    EXPECT_EQ(resolveBatchBackend(BatchBackend::AUTO, kinds), BatchBackend::PROCESS);
    EXPECT_EQ(resolveBatchBackend(BatchBackend::PROCESS, kinds), BatchBackend::PROCESS);
    EXPECT_THROW((void)resolveBatchBackend(BatchBackend::NATIVE, kinds), std::invalid_argument);
}

TEST(BatchBackendTest, MixedPythonAndNativeOrGraphAreRejectedForEveryBackend) {
    for (const auto& kinds : std::vector<std::vector<StrategyKind>>{
             {StrategyKind::PYTHON, StrategyKind::NATIVE},
             {StrategyKind::GRAPH, StrategyKind::PYTHON},
             {StrategyKind::NATIVE, StrategyKind::GRAPH, StrategyKind::PYTHON}}) {
        for (const auto backend : {BatchBackend::AUTO, BatchBackend::NATIVE, BatchBackend::PROCESS}) {
            EXPECT_THROW((void)resolveBatchBackend(backend, kinds), std::invalid_argument);
        }
    }
}

TEST(BatchBackendTest, EmptyBatchPreservesRequestedBackend) {
    for (const auto backend : {BatchBackend::AUTO, BatchBackend::NATIVE, BatchBackend::PROCESS}) {
        EXPECT_EQ(resolveBatchBackend(backend, {}), backend);
    }
}

TEST(BatchBackendTest, UnknownEnumsAreRejectedIncludingEmptyBatches) {
    const auto invalid = static_cast<BatchBackend>(99);
    EXPECT_THROW((void)resolveBatchBackend(invalid, {}), std::invalid_argument);
    const std::vector<StrategyKind> native{StrategyKind::NATIVE};
    EXPECT_THROW((void)resolveBatchBackend(invalid, native), std::invalid_argument);
    for (const auto backend : {BatchBackend::AUTO, BatchBackend::NATIVE, BatchBackend::PROCESS}) {
        const std::vector<StrategyKind> unknown{static_cast<StrategyKind>(99)};
        EXPECT_THROW((void)resolveBatchBackend(backend, unknown), std::invalid_argument);
        const std::vector<StrategyKind> partly_unknown{StrategyKind::PYTHON, static_cast<StrategyKind>(99)};
        EXPECT_THROW((void)resolveBatchBackend(backend, partly_unknown), std::invalid_argument);
    }
}
