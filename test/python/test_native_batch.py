"""Native batch bindings preserve single-run semantics and own native snapshots."""
import datetime as dt
import gc
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import pytest
import backtesting as bt
from backtesting.batch import (
    BacktestErrorPhase, BacktestStatus, BatchBackend, BatchConfig, GraphJob,
    MeanReversionJob, NativeBatchRunner, PythonBacktestJob, PythonStrategySpec,
    SmaCrossoverJob, StatefulSmaCrossoverJob,
)


def market(count=None):
    prices = np.asarray([100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100,
                         99,100,100,100,100,100,95,105,95,105,100,100,100,100,100], dtype=float)
    if count is not None:
        prices = 100. + np.arange(count, dtype=float) % 31
    dates = [(dt.date(2024, 1, 1) + dt.timedelta(days=i)).isoformat() for i in range(len(prices))]
    return bt.HistoricalMarketData(dates, ["MSFT"], prices, prices, prices, prices, np.ones_like(prices))


def universe_for(data):
    return bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))


def plan(universe):
    builder = bt.GraphBuilder()
    weight = builder.parameter("weight", .5)
    builder.set_output({"MSFT": weight.sma(2)})
    return builder.compile_plan(universe)


def metrics(value):
    return tuple(getattr(value, key) for key in ("total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"))


@pytest.mark.parametrize("job_type,strategy_type", [(MeanReversionJob, bt.MeanReversionStrategy),
    (SmaCrossoverJob, bt.SmaCrossoverStrategy), (StatefulSmaCrossoverJob, bt.StatefulSmaCrossoverStrategy)])
def test_native_job_types_match_serial_engine_and_repeat_with_fresh_state(job_type, strategy_type):
    data = market()
    universe = universe_for(data)
    execution = bt.ExecutionModel(1, 2)
    jobs, expected = [], []
    for i, window in enumerate((5, 8, 12)):
        config = bt.BacktestConfig(initial_cash=10000. + i,
            financing=bt.FinancingConfig(cash_interest_rate=.01, dividends=[bt.DividendPayment(0, data.dates[12], .1)]))
        kwargs = dict(instrument_index=0, window=window, entry=1.2, exit=.4) if job_type is MeanReversionJob else dict(instrument_index=0, short_window=2, long_window=window)
        jobs.append(job_type(str(i), **kwargs, config=config, execution_model=execution))
        expected.append(metrics(bt.BacktestEngine(config).run(strategy_type(**kwargs), universe, data, execution).metrics))
    runner = NativeBatchRunner()
    for workers in (1, 2, 4, 2):
        result = runner.run(jobs, universe, data, BatchConfig(max_workers=workers))
        assert [row.candidate_id for row in result] == ["0", "1", "2"]
        assert [metrics(row.metrics) for row in result] == expected
        assert all(row.status == BacktestStatus.SUCCESS and row.error is None for row in result)
        assert all(row.parameters["instrument_index"] == 0 for row in result)
        assert result[0].parameters == jobs[0].parameters


def test_graph_plans_overrides_and_results_survive_source_lifetimes():
    data = market()
    universe = universe_for(data)
    compiled = plan(universe)
    jobs = [GraphJob(str(i), compiled, {"weight": weight}) for i, weight in enumerate((.1, .5, .8))]
    expected = [metrics(bt.BacktestEngine().run(bt.GraphStrategy(compiled, job.overrides), universe, data).metrics) for job in jobs]
    del compiled
    gc.collect()
    results = NativeBatchRunner().run(jobs, universe, data, BatchConfig(max_workers=3))
    assert [metrics(row.metrics) for row in results] == expected
    assert [row.parameters for row in results] == [{"weight": .1}, {"weight": .5}, {"weight": .8}]
    saved_metrics = results[1].metrics
    del jobs, results, universe, data
    gc.collect()
    assert metrics(saved_metrics) == expected[1]


def test_candidate_errors_are_deferred_and_keep_successful_results():
    data = market()
    universe = universe_for(data)
    jobs = [MeanReversionJob("good", window=5), MeanReversionJob("bad-window", window=1),
            MeanReversionJob("bad-config", config=bt.BacktestConfig(initial_cash=-1)),
            MeanReversionJob("bad-index", instrument_index=9)]
    results = NativeBatchRunner().run(jobs, universe, data, BatchConfig(max_workers=2))
    assert results[0].status == BacktestStatus.SUCCESS
    for row in results[1:]:
        assert row.status == BacktestStatus.FAILED and row.metrics is None
        assert row.error.message
    assert results[1].error.phase == BacktestErrorPhase.INITIALIZATION
    assert results[2].error.phase == BacktestErrorPhase.INITIALIZATION
    assert results[3].error.phase == BacktestErrorPhase.EXECUTION
    saved = results[1].error
    del results
    gc.collect()
    assert saved.phase == BacktestErrorPhase.INITIALIZATION and saved.message


def test_graph_parameter_errors_are_candidate_local():
    data = market()
    universe = universe_for(data)
    compiled = plan(universe)
    jobs = [GraphJob("unknown", compiled, {"unknown": .2}), GraphJob("wrong-type", compiled, {"weight": 1}),
            GraphJob("valid", compiled, {"weight": .2})]
    results = NativeBatchRunner().run(jobs, universe, data)
    assert [row.status for row in results] == [BacktestStatus.FAILED, BacktestStatus.FAILED, BacktestStatus.SUCCESS]
    assert all(row.error.phase == BacktestErrorPhase.INITIALIZATION for row in results[:2])


def test_job_configuration_and_exposed_properties_are_detached_snapshots():
    config = bt.BacktestConfig(initial_cash=1234., financing=bt.FinancingConfig(dividends=[bt.DividendPayment(0, "2024-01-03", .1)]))
    job = MeanReversionJob("owned", window=5, config=config)
    config.initial_cash = -1.
    config.financing = bt.FinancingConfig()
    snapshot = job.config
    snapshot.initial_cash = 99.
    snapshot.financing = bt.FinancingConfig()
    metadata = job.parameters
    metadata["window"] = 999
    assert job.config.initial_cash == 1234.
    assert len(job.config.financing.dividends) == 1
    assert job.parameters["window"] == 5
    assert job.window == 5 and job.entry == 2. and job.exit == .5
    with pytest.raises(AttributeError):
        job.window = 2
    data = market()
    result = NativeBatchRunner().run([job], universe_for(data), data)[0]
    metadata = result.parameters
    metadata.clear()
    assert result.parameters["window"] == 5
    with pytest.raises(AttributeError):
        result.status = BacktestStatus.FAILED


def test_config_and_batch_validation_reject_invalid_requests():
    data = market()
    universe = universe_for(data)
    runner = NativeBatchRunner()
    assert BatchConfig().max_workers is None and BatchConfig().backend == BatchBackend.AUTO
    with pytest.raises(ValueError):
        BatchConfig(max_workers=0)
    with pytest.raises((TypeError, OverflowError)):
        BatchConfig(max_workers=-1)
    for backend in (BatchBackend.AUTO, BatchBackend.NATIVE, BatchBackend.PROCESS):
        assert runner.run([], universe, data, BatchConfig(backend, 2)) == []
    job = MeanReversionJob("one")
    with pytest.raises(ValueError, match="Duplicate"):
        runner.run([job, job], universe, data)
    with pytest.raises(ValueError, match="Process"):
        runner.run([job], universe, data, BatchConfig(BatchBackend.PROCESS))
    config = BatchConfig()
    config.max_workers = 0
    with pytest.raises(ValueError):
        runner.run([], universe, data, config)
    with pytest.raises((TypeError, ValueError)):
        runner.run([job], universe, None)
    wrong = bt.InstrumentUniverse(["AAPL"], bt.InstrumentRegistry(["AAPL"]))
    with pytest.raises(ValueError):
        runner.run([job], wrong, data)


def test_callbacks_factories_existing_strategies_and_mixed_jobs_are_rejected():
    class Callback:
        def on_bar(self, context):
            raise AssertionError("must not execute Python")
    data = market()
    universe = universe_for(data)
    runner = NativeBatchRunner()
    for invalid_sequence in ("", b"", bytearray()):
        with pytest.raises(TypeError, match="sequence of native job"):
            runner.run(invalid_sequence, universe, data)
    for unsupported in (Callback(), lambda: Callback(), bt.MeanReversionStrategy(), PythonStrategySpec("x", "Factory")):
        with pytest.raises(TypeError, match="Python callbacks/factories"):
            runner.run([unsupported], universe, data)
    for mixed in ([MeanReversionJob("one"), SmaCrossoverJob("two", 0, 2, 5)],
                  [GraphJob("one", plan(universe)), MeanReversionJob("two")],
                  [MeanReversionJob("one"), Callback()]):
        with pytest.raises(TypeError, match="homogeneous"):
            runner.run(mixed, universe, data)
    builder = bt.GraphBuilder()
    builder.set_output({"MSFT": builder.constant(.5)})
    with pytest.raises(TypeError, match="compile_plan"):
        GraphJob("wrong", builder.compile(universe))


def test_result_and_input_lifetimes_when_calling_from_python_thread():
    data = market(2000)
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    compiled = plan(universe)
    jobs = [GraphJob(str(i), compiled) for i in range(10)]
    with ThreadPoolExecutor(max_workers=1) as pool:
        future = pool.submit(NativeBatchRunner().run, jobs, universe, data, BatchConfig(max_workers=2))
        del jobs, compiled, registry, universe, data
        gc.collect()
        results = future.result(timeout=10)
    assert len(results) == 10 and all(row.status == BacktestStatus.SUCCESS for row in results)


def test_native_batch_releases_gil_for_computation_and_waiting():
    data = market(20000)
    universe = universe_for(data)
    compiled = plan(universe)
    jobs = [GraphJob(str(i), compiled) for i in range(8)]
    ready, stop = threading.Event(), threading.Event()
    stamps = []
    def observe():
        ready.wait()
        while not stop.is_set():
            stamps.append(time.perf_counter())
            time.sleep(.001)
    observer = threading.Thread(target=observe)
    observer.start()
    old_interval = sys.getswitchinterval()
    try:
        sys.setswitchinterval(10.)
        ready.set()
        before = time.perf_counter()
        results = NativeBatchRunner().run(jobs, universe, data, BatchConfig(max_workers=2))
        after = time.perf_counter()
    finally:
        stop.set()
        observer.join(timeout=5)
        sys.setswitchinterval(old_interval)
    assert len(results) == 8
    assert any(before < stamp < after for stamp in stamps)
