"""Statically checked examples of the public, typed package surface."""
from matplotlib.axes import Axes
from matplotlib.figure import Figure
from typing_extensions import assert_type

import backtesting as bt
from backtesting import plotting
from backtesting.types import Strategy


def run_and_plot(data: bt.HistoricalMarketData, compiled: bt.CompiledStrategy) -> Figure:
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100_000.0))
    policy: Strategy = bt.GraphStrategy(compiled)
    result = engine.run(policy, universe, data, bt.ExecutionModel(commission_bps=1.0))
    assert_type(result, bt.BacktestResult)
    assert_type(result.equity_curve, list[float])
    assert_type(result.signals, list[bt.StrategySignal])
    assert_type(result.metrics.annual_return, float | None)
    assert_type(result.risk_history, list[bt.PortfolioRisk])
    assert_type(result.final_valuation.cash, float)
    assert_type(plotting.equity(result), Axes)
    assert_type(plotting.drawdown(result), Axes)
    assert_type(plotting.performance(result), Axes)
    return plotting.overview(result)


def build_expression(graph: bt.GraphBuilder) -> bt.Expression:
    price = graph.close("MSFT")
    assert_type(price.sma(20), bt.Expression)
    assert_type(bt.where(price > price.sma(20), 1.0, 0.0), bt.Expression)
    return price.returns()


def compile_graph(graph: bt.GraphBuilder, universe: bt.InstrumentUniverse) -> bt.GraphStrategy:
    strategy = graph.compile(universe)
    assert_type(strategy, bt.GraphStrategy)
    assert_type(strategy.fresh_instance(), bt.GraphStrategy)
    assert_type(graph.compile_plan(universe), bt.CompiledStrategy)
    return strategy


class QuantityCallback:
    def on_bar(self, context: bt.StrategyContext) -> bt.TargetQuantities | None:
        assert_type(context.cash, float)
        assert_type(context.equity, float)
        assert_type(context.in_position(), bool)
        assert_type(context.position_quantity("MSFT"), float)
        assert_type(context.average_entry_price(0), float)
        assert_type(context.pending_quantity(0), float)
        assert_type(context.close_history("MSFT", 1), bt.types.FloatArray)
        assert_type(context.bar(0), bt.Bar)
        if context.bar_index == 0:
            return bt.TargetQuantities([2.0])
        return None


def run_callback(data: bt.HistoricalMarketData, universe: bt.InstrumentUniverse) -> bt.BacktestResult:
    callback: bt.StrategyCallback = QuantityCallback()
    strategy: Strategy = callback
    return bt.BacktestEngine().run(strategy, universe, data)


def run_compiled(data: bt.HistoricalMarketData, universe: bt.InstrumentUniverse,
                 compiled: bt.CompiledStrategy) -> bt.BacktestResult:
    strategy: Strategy = compiled
    result = bt.BacktestEngine().run(strategy, universe, data)
    assert_type(result, bt.BacktestResult)
    return result


def plot_report(data: bt.HistoricalMarketData, result: bt.BacktestResult,
                config: bt.BacktestConfig, execution: bt.ExecutionModel) -> Figure:
    benchmark = plotting.buy_and_hold(data, config=config, execution_model=execution)
    assert_type(benchmark, bt.BacktestResult)
    assert_type(plotting.prices(result, data, instrument=0), Axes)
    return plotting.overview(result, data=data, benchmark=benchmark,
                             panels=("prices", "equity", "performance"))


def use_indicators(values: list[float | None]) -> None:
    from backtesting.indicators import SMA, RollingStd, Lag
    assert_type(SMA.calculate(values), float | None)
    assert_type(SMA.batch(values, 3), list[float | None])
    assert_type(RollingStd(3, 1).update(None), float | None)
    assert_type(Lag(2).value, float | None)
    assert_type(bt.StatefulSmaCrossoverStrategy(0, 2, 4).fresh_instance(), bt.StatefulSmaCrossoverStrategy)


def describe_python_job() -> None:
    from backtesting.batch import MarketDataSpec, PythonBacktestJob, PythonStrategySpec
    spec = PythonStrategySpec("strategies", "Factory", {"window": 20})
    job = PythonBacktestJob("candidate-1", spec, MarketDataSpec({"MSFT": "/data/MSFT.csv"}))
    payload = job.to_payload()
    assert_type(payload, dict[str, object])
    assert_type(PythonBacktestJob.from_payload(payload), PythonBacktestJob)
    assert_type(PythonStrategySpec.from_payload(spec.to_payload()), PythonStrategySpec)
    assert_type(MarketDataSpec.from_payload(job.data.to_payload()), MarketDataSpec)


def run_native_batch(data: bt.HistoricalMarketData, universe: bt.InstrumentUniverse,
                     compiled: bt.CompiledStrategy) -> None:
    from backtesting.batch import BatchConfig, CandidateResult, GraphJob, MeanReversionJob, NativeBatchRunner
    runner = NativeBatchRunner()
    results = runner.run([GraphJob("graph", compiled, {"weight": .5})], universe, data, BatchConfig(max_workers=2))
    assert_type(results, list[CandidateResult])
    assert_type(results[0].metrics, bt.PerformanceMetrics | None)
    assert_type(results[0].candidate_id, str)
    assert_type(runner.run([MeanReversionJob("mean", window=20)], universe, data), list[CandidateResult])


def run_python_processes() -> None:
    from backtesting.batch import (
        MarketDataSpec, MetricsSnapshot, ProcessBatchRunner, ProcessCandidateResult,
        PythonBacktestJob, PythonStrategySpec,
    )
    job = PythonBacktestJob("python-20", PythonStrategySpec("strategies", "Factory", {"window": 20}),
                            MarketDataSpec({"MSFT": "/data/MSFT.csv"}))
    results = ProcessBatchRunner().run([job], max_pending=2)
    assert_type(results, list[ProcessCandidateResult])
    assert_type(results[0].metrics, MetricsSnapshot | None)
    assert_type(results[0].parameters, dict[str, object])

# Unified facade accepts native jobs and Python descriptions.
from backtesting.batch import BatchRunner, BatchJob, BatchResults

def unified_batch(jobs: list[BatchJob]) -> BatchResults:
    return BatchRunner().run(jobs)

# Parameter generation and filtering have a public typed API.
from backtesting.optimization import ParameterGrid, ParameterSelection, ParameterCombination

def parameter_selection() -> ParameterSelection:
    grid = ParameterGrid({"window": [10, 20], "entry": [1.0, 2.0]})
    combination: ParameterCombination = next(iter(grid))
    assert combination.index == 0
    return grid.select([lambda p: p["window"] != 10])

from typing import Mapping
from backtesting.batch import MeanReversionJob
from backtesting.optimization import GridSearchConfig, GridSearch, OptimizationResult, ParameterValue

def grid_job(candidate_id: str, parameters: Mapping[str, ParameterValue]) -> MeanReversionJob:
    window = parameters["window"]
    if type(window) is not int:
        raise TypeError("window must be int")
    return MeanReversionJob(candidate_id, window=window)

def configured_search() -> GridSearch:
    return GridSearch(GridSearchConfig(ParameterGrid({"window": [10, 20]}), grid_job))

from backtesting.optimization import (
    ObjectiveConfig, OptimizationDirection, RankedCandidate, RankingResult,
)

from backtesting.optimization import Optimizer, TrainTestEvaluator
optimizer = Optimizer(algorithm=configured_search(), evaluator=TrainTestEvaluator(
    objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE)))

def ranked_search(result: OptimizationResult) -> RankingResult:
    ranking = optimizer.rank(result, objective=ObjectiveConfig("sharpe_ratio", OptimizationDirection.MAXIMIZE),
        constraints=[lambda candidate: candidate.metrics.max_drawdown <= 0.30],
    )
    assert_type(ranking.best, RankedCandidate | None)
    assert_type(ranking.top(5), tuple[RankedCandidate, ...])
    if ranking.best is not None:
        assert_type(ranking.best.parameters, Mapping[str, ParameterValue])
        assert_type(ranking.best.objective_value, float)
    return ranking

from backtesting.optimization import RecordValue

def export_search(result: OptimizationResult) -> list[dict[str, RecordValue]]:
    ranking = optimizer.rank(result, objective=ObjectiveConfig("total_return", OptimizationDirection.MAXIMIZE))
    optimizer.to_csv(result, "optimization.csv", ranking=ranking, order="ranked")
    optimizer.plot(result, x="window", metric="total_return")
    optimizer.plot(result, x="window", y="entry", metric="sharpe_ratio")
    return optimizer.to_records(result, ranking=ranking)

from backtesting.optimization import TrainTestConfig, TrainTestSplit

def train_test_boundaries(data: bt.HistoricalMarketData) -> TrainTestSplit:
    split = TrainTestConfig(train_fraction=0.8).split(data)
    assert_type(split.train_slice, slice)
    assert_type(split.test_slice, slice)
    return split

def sliced_data(data: bt.HistoricalMarketData) -> bt.HistoricalMarketData:
    split = TrainTestConfig().split(data)
    training = data.slice(0, split.train_stop)
    assert_type(training, bt.HistoricalMarketData)
    return training

from backtesting.batch import MarketDataSpec

def windowed_python_data() -> MarketDataSpec:
    return MarketDataSpec({"MSFT": "/data/MSFT.csv"}, start_bar=0, stop_bar=100)
