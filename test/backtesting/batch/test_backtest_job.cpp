#include "backtesting/batch/backtest_job.hpp"
#include "batch_test_helpers.hpp"
#include "strategy/sma_crossover_strategy.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <type_traits>

namespace {
struct ValueFactory { StatefulSmaCrossoverStrategy operator()() const { return {0, 1, 2}; } };
struct ReferenceFactory { StatefulSmaCrossoverStrategy& operator()() const; };
struct RvalueReferenceFactory { StatefulSmaCrossoverStrategy&& operator()() const; };
struct PointerFactory { StatefulSmaCrossoverStrategy* operator()() const; };
struct SharedPointerFactory { std::shared_ptr<StatefulSmaCrossoverStrategy> operator()() const; };
struct WrongFactory { int operator()() const; };
struct VoidFactory { void operator()() const; };
struct MutableFactory { StatefulSmaCrossoverStrategy operator()(); };
struct ArgumentFactory { StatefulSmaCrossoverStrategy operator()(int) const; };
static_assert(StrategyFactory<ValueFactory>);
static_assert(!StrategyFactory<ReferenceFactory>);
static_assert(!StrategyFactory<RvalueReferenceFactory>);
static_assert(!StrategyFactory<PointerFactory>);
static_assert(!StrategyFactory<SharedPointerFactory>);
static_assert(!StrategyFactory<WrongFactory>);
static_assert(!StrategyFactory<VoidFactory>);
static_assert(!StrategyFactory<MutableFactory>);
static_assert(!StrategyFactory<ArgumentFactory>);
static_assert(!StrategyFactory<int>);
}

TEST(GraphBacktestJobTest, SharedPlanCreatesIndependentRuntimeAndEmissionState) {
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    GraphBacktestJob first{CandidateId{"first"}, batch_test::plan(universe), {{"weight", .25}}};
    GraphBacktestJob second{CandidateId{"second"}, first.graph, first.parameters};
    EXPECT_EQ(first.graph.get(), second.graph.get());
    auto a = first.makeStrategy();
    auto b = second.makeStrategy();
    const BacktestEngine engine{first.config};
    const auto result = engine.run(a, universe, data, first.execution_model);
    ASSERT_EQ(result.fills().size(), 1u);
    ASSERT_EQ(result.signals().size(), 1u);
    EXPECT_EQ(result.signals()[0].bar_index, 1u);
    EXPECT_DOUBLE_EQ(std::get<TargetWeights>(result.signals()[0].target)[0], .25);
    batch_test::expectSameResult(result, engine.run(b, universe, data, second.execution_model));
    auto fresh = first.makeStrategy();
    batch_test::expectSameResult(result, engine.run(fresh, universe, data, first.execution_model));
    EXPECT_THROW((void)engine.run(a, universe, data, first.execution_model), std::invalid_argument);
}

TEST(GraphBacktestJobTest, RuntimeRetainsPlanAndOverridesAfterJobIsDestroyed) {
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    auto strategy = [&] {
        GraphBacktestJob job{CandidateId{"temporary"}, batch_test::plan(universe), {{"weight", .75}}};
        auto strategy = job.makeStrategy();
        job.parameters[0].value = .1;
        return strategy;
    }();
    const auto result = BacktestEngine{BacktestConfig{}}.run(strategy, universe, data);
    ASSERT_EQ(result.signals().size(), 1u);
    EXPECT_DOUBLE_EQ(std::get<TargetWeights>(result.signals()[0].target)[0], .75);
}

TEST(GraphBacktestJobTest, InitializationErrorsRemainCandidateLocalAndDeferred) {
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    GraphBacktestJob job{CandidateId{"invalid"}, nullptr};
    EXPECT_THROW((void)job.makeStrategy(), std::invalid_argument);
    job.graph = batch_test::plan(universe);
    for (const auto& parameters : std::vector<std::vector<ParameterOverride>>{
             {{"missing", .5}}, {{"weight", std::int64_t{1}}},
             {{"weight", .2}, {"weight", .3}}, {{"weight", std::numeric_limits<double>::quiet_NaN()}}}) {
        job.parameters = parameters;
        EXPECT_THROW((void)job.makeStrategy(), std::invalid_argument);
    }
    job.parameters = {{"weight", .5}};
    EXPECT_NO_THROW((void)job.makeStrategy());
}

TEST(GraphBacktestJobTest, OwnsParametersAndBacktestConfiguration) {
    BacktestConfig config;
    config.initial_cash = 1234.;
    config.record_signals = false;
    std::vector<ParameterOverride> parameters{{"weight", .25}};
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    GraphBacktestJob job{CandidateId{"owned"}, batch_test::plan(universe), parameters, config,
                        BatchExecutionModel{FixedBpsSlippage{2.}, ProportionalCommission{1.}}};
    parameters.clear();
    config.initial_cash = 1.;
    config.record_signals = true;
    ASSERT_EQ(job.parameters.size(), 1u);
    EXPECT_DOUBLE_EQ(job.config.initial_cash, 1234.);
    EXPECT_FALSE(job.config.record_signals);
    EXPECT_DOUBLE_EQ(job.execution_model.slippage().bps(), 2.);
    EXPECT_DOUBLE_EQ(job.execution_model.commission().bps(), 1.);
    auto strategy = job.makeStrategy();
    const auto result = BacktestEngine{job.config}.run(strategy, universe, data, job.execution_model);
    EXPECT_DOUBLE_EQ(result.equityCurve()[0], 1234.);
    EXPECT_FALSE(result.signalsRecorded());
    ASSERT_EQ(result.fills().size(), 1u);
    EXPECT_GT(result.fills()[0].fee(), 0.);
}

TEST(NativeBacktestJobTest, FactoryRunsOnlyOnDemandAndCreatesFreshState) {
    int calls = 0;
    const auto factory = [&calls, long_window = std::size_t{2}] {
        ++calls;
        return StatefulSmaCrossoverStrategy{0, 1, long_window};
    };
    const NativeBacktestJob<decltype(factory)> job{CandidateId{"native"}, factory, {{"long_window", std::int64_t{2}}}};
    EXPECT_EQ(calls, 0);
    auto a = job.makeStrategy();
    auto b = job.makeStrategy();
    EXPECT_EQ(calls, 2);
    EXPECT_EQ(a.longWindow(), 2u);
    const auto data = batch_test::data();
    const auto registry = batch_test::registry();
    const auto universe = InstrumentUniverse::fromInstrumentIds(data.instrumentIds(), registry);
    const BacktestEngine engine{job.config};
    const auto result = engine.run(a, universe, data, job.execution_model);
    ASSERT_FALSE(result.fills().empty());
    batch_test::expectSameResult(result, engine.run(b, universe, data, job.execution_model));
    auto fresh = job.makeStrategy();
    batch_test::expectSameResult(result, engine.run(fresh, universe, data, job.execution_model));
    EXPECT_THROW((void)engine.run(a, universe, data, job.execution_model), std::invalid_argument);
}

TEST(NativeBacktestJobTest, FactoryErrorsPropagateOnlyWhenConstructingStrategy) {
    const auto factory = []() -> StatefulSmaCrossoverStrategy { throw std::runtime_error("factory failed"); };
    const NativeBacktestJob<decltype(factory)> job{CandidateId{"failed"}, factory};
    EXPECT_THROW((void)job.makeStrategy(), std::runtime_error);
}

TEST(NativeBacktestJobTest, OwnsCapturedConfigurationAndParameterMetadata) {
    auto window = std::size_t{3};
    const auto factory = [window] { return StatefulSmaCrossoverStrategy{0, 1, window}; };
    BacktestConfig config;
    config.initial_cash = 4321.;
    std::vector<ParameterOverride> parameters{{"long_window", std::int64_t{3}}};
    const NativeBacktestJob<decltype(factory)> job{CandidateId{"owned"}, factory, parameters, config};
    window = 99;
    parameters.clear();
    config.initial_cash = 1.;
    EXPECT_EQ(job.makeStrategy().longWindow(), 3u);
    ASSERT_EQ(job.parameters.size(), 1u);
    EXPECT_EQ(std::get<std::int64_t>(job.parameters[0].value), 3);
    EXPECT_DOUBLE_EQ(job.config.initial_cash, 4321.);
}
