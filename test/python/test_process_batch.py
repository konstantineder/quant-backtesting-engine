import csv
import importlib
import json
import multiprocessing
from pathlib import Path
import pickle

import pytest
import backtesting as bt
from backtesting.batch import (
    BacktestErrorPhase, BacktestStatus, BatchBackend, BatchConfig, BatchExecutionError,
    MarketDataSpec, MetricsSnapshot, ProcessBacktestError, ProcessBatchRunner,
    ProcessCandidateResult, ProcessProfileConfig, PythonBacktestJob, PythonStrategySpec,
)
from backtesting.batch.process_worker import load_market_data, native_config


@pytest.fixture
def spec(tmp_path):
    prices = [100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100]
    path = tmp_path / "MSFT.csv"
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["Date", "Open", "High", "Low", "Close", "Volume"])
        for i, price in enumerate(prices):
            writer.writerow([f"2024-01-{i+1:02d}", price, price+1, price-1, price, 100000])
    return MarketDataSpec({"MSFT": str(path)})


def make_job(spec, index="one", factory="CounterStrategy", kwargs=None):
    return PythonBacktestJob(index, PythonStrategySpec("process_strategy_fixtures", factory, kwargs or {}), spec,
                            parameters={"nested": [True, {"label": index}]})


def metric_tuple(value):
    return tuple(getattr(value, name) for name in ("total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"))


def serial_reference(job):
    data = load_market_data(job.data)
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    factory = importlib.import_module(job.strategy.module)
    for name in job.strategy.qualname.split("."):
        factory = getattr(factory, name)
    strategy = factory(**job.strategy.kwargs)
    return bt.BacktestEngine(native_config(job)).run(strategy, universe, data, bt.ExecutionModel(**job.execution_config))


@pytest.mark.parametrize("factory,kwargs", [("mean", {"window": 5, "entry": 1.2, "exit": .4}),
                                            ("sma", {"short_window": 2, "long_window": 5})])
def test_process_metrics_match_serial_with_financing_and_costs(spec, factory, kwargs):
    jobs = [make_job(spec, str(i), factory, kwargs) for i in range(3)]
    for i, job in enumerate(jobs):
        job.backtest_config["initial_cash"] = 10000. + i
        job.backtest_config["record_signals"] = False
        job.backtest_config["financing"] = {"cash_interest_rate": .01, "borrowing_rate": .02,
            "short_borrow_rate": .03, "day_count_basis": 360.,
            "dividends": [{"instrument": 0, "date": "2024-01-13", "amount_per_unit": .1}]}
        job.execution_config = {"commission_bps": 1., "slippage_bps": 2.}
    expected = [metric_tuple(serial_reference(job).metrics) for job in jobs]
    original = [job.to_payload() for job in jobs]
    runner = ProcessBatchRunner()
    for workers in (1, 2):
        results = runner.run(jobs, BatchConfig(max_workers=workers), max_pending=2)
        assert [row.candidate_id for row in results] == [job.candidate_id for job in jobs]
        assert [metric_tuple(row.metrics) for row in results] == expected
        assert all(row.status == BacktestStatus.SUCCESS for row in results)
        assert all(row.diagnostics["data_load_count"] == 1 for row in results)
        assert runner.last_run_diagnostics["start_method"] == "spawn"
        assert runner.last_run_diagnostics["peak_pending"] <= 2
    assert [job.to_payload() for job in jobs] == original


def test_workers_overlap_cache_data_once_and_close_before_return(spec, tmp_path):
    before = {child.pid for child in multiprocessing.active_children()}
    jobs = [make_job(spec, str(i), "RendezvousStrategy", {"directory": str(tmp_path)}) for i in range(8)]
    runner = ProcessBatchRunner()
    results = runner.run(jobs, BatchConfig(max_workers=2), max_pending=3)
    assert all(row.status == BacktestStatus.SUCCESS for row in results)
    pids = {row.diagnostics["worker_pid"] for row in results}
    assert len(pids) == 2
    assert all(row.diagnostics["data_load_count"] == 1 for row in results)
    assert all(row.diagnostics["worker_initialization_ns"] > 0 for row in results)
    assert not pids & {child.pid for child in multiprocessing.active_children()}
    assert {child.pid for child in multiprocessing.active_children()} <= before
    assert runner.last_run_diagnostics["peak_pending"] <= 3
    assert runner.last_run_diagnostics["completed"] == 8
    # A subsequent batch has fresh processes/strategies and the same results.
    repeat = runner.run([make_job(spec, str(i)) for i in range(4)], BatchConfig(max_workers=1), max_pending=1)
    assert all(row.status == BacktestStatus.SUCCESS for row in repeat)
    assert all(row.diagnostics["data_load_count"] == 1 for row in repeat)
    assert runner.last_run_diagnostics["peak_pending"] == 1


def test_candidate_errors_are_isolated_and_keep_tracebacks(spec):
    jobs = [make_job(spec, "good"), make_job(spec, "constructor", "bad_constructor"),
            make_job(spec, "callback", "ErrorStrategy"), make_job(spec, "wrong-interface", "not_strategy"),
            make_job(spec, "import")]
    jobs[-1].strategy.module = "missing_module_for_process_test"
    results = ProcessBatchRunner().run(jobs, BatchConfig(max_workers=2), max_pending=2)
    assert results[0].status == BacktestStatus.SUCCESS
    for row in results[1:]:
        assert row.status == BacktestStatus.FAILED and row.metrics is None
        assert row.error.exception_type and row.error.traceback
    assert results[1].error.phase == BacktestErrorPhase.INITIALIZATION
    assert results[2].error.phase == BacktestErrorPhase.EXECUTION
    assert results[3].error.phase == BacktestErrorPhase.INITIALIZATION
    assert results[4].error.phase == BacktestErrorPhase.INITIALIZATION
    assert "bad constructor" in results[1].error.message


@pytest.mark.parametrize("factory", ["crash", "fatal_memory"])
def test_fatal_process_errors_report_completed_and_unconfirmed_ids_and_cleanup(spec, factory):
    before = {child.pid for child in multiprocessing.active_children()}
    jobs = [make_job(spec, "confirmed"), make_job(spec, "fatal", factory), make_job(spec, "not-submitted")]
    runner = ProcessBatchRunner()
    with pytest.raises(BatchExecutionError) as caught:
        runner.run(jobs, BatchConfig(max_workers=1), max_pending=1)
    assert [row.candidate_id for row in caught.value.completed_results] == ["confirmed"]
    assert caught.value.incomplete_ids == ("fatal", "not-submitted")
    assert caught.value.__cause__ is not None
    assert runner.last_run_diagnostics["submitted"] == 2
    assert {child.pid for child in multiprocessing.active_children()} <= before


def test_invalid_shared_csv_is_infrastructure_failure(spec):
    Path(spec.files["MSFT"]).write_text("invalid,csv\n1,2\n")
    with pytest.raises(BatchExecutionError) as caught:
        ProcessBatchRunner().run([make_job(spec)], BatchConfig(max_workers=1))
    assert caught.value.completed_results == ()
    assert caught.value.incomplete_ids == ("one",)
    assert "requires Date/Open/High/Low/Close/Volume" in str(caught.value)


def test_preflight_and_empty_batches_never_start_pool(spec, monkeypatch):
    import backtesting.batch.process_runner as module
    def forbidden(*args, **kwargs):
        raise AssertionError("must not create pool")
    monkeypatch.setattr(module, "ProcessPoolExecutor", forbidden)
    runner = ProcessBatchRunner()
    for backend in (BatchBackend.AUTO, BatchBackend.NATIVE, BatchBackend.PROCESS):
        assert runner.run([], BatchConfig(backend)) == []
    for pending in (0, -1, True):
        with pytest.raises(ValueError):
            runner.run([], max_pending=pending)
    config = BatchConfig()
    config.max_workers = 0
    with pytest.raises(ValueError):
        runner.run([], config)
    with pytest.raises(ValueError, match="Duplicate"):
        runner.run([make_job(spec), make_job(spec)])
    with pytest.raises(ValueError, match="Native"):
        runner.run([make_job(spec)], BatchConfig(BatchBackend.NATIVE))
    other = MarketDataSpec({"OTHER": spec.files["MSFT"]})
    with pytest.raises(ValueError, match="MarketDataSpec"):
        runner.run([make_job(spec), make_job(other, "different")])
    with pytest.raises(TypeError):
        runner.run([object()])
    missing = MarketDataSpec({"MSFT": "/nonexistent/process-test.csv"})
    with pytest.raises(ValueError, match="does not exist"):
        runner.run([make_job(missing)])


def test_process_profiles_are_bounded_and_saved_for_failed_candidates(spec, tmp_path):
    runner = ProcessBatchRunner()
    jobs = [make_job(spec, "../unsafe-id", "bad_constructor"), make_job(spec, "second"), make_job(spec, "third")]
    results = runner.run(jobs, BatchConfig(max_workers=1),
                         profiling=ProcessProfileConfig(tmp_path, max_candidates=2))
    assert results[0].status == BacktestStatus.FAILED
    directory = tmp_path / runner.last_run_diagnostics["batch_id"]
    assert (directory / "main.prof").exists()
    assert (directory / "candidate-0.prof").exists()
    assert (directory / "candidate-1.prof").exists()
    assert not (directory / "candidate-2.prof").exists()
    assert list(directory.glob("worker-*-init.prof"))
    for order in ("calls", "tottime", "cumulative"):
        assert (directory / f"candidate-0-{order}.txt").stat().st_size > 0
    assert json.loads((directory / "candidates.json").read_text())["candidates"][0]["candidate_id"] == "../unsafe-id"


def test_result_payloads_roundtrip_and_own_nested_metadata():
    parameters = {"nested": [1, {"value": True}]}
    metrics = MetricsSnapshot(.1, None, .2, .3, .4, 10)
    for original in (ProcessCandidateResult.success("ok", parameters, metrics),
                     ProcessCandidateResult.failure("bad", parameters,
                         ProcessBacktestError(BacktestErrorPhase.EXECUTION, "", "ValueError", "traceback"))):
        payload = original.to_payload()
        assert ProcessCandidateResult.from_payload(json.loads(json.dumps(payload))) == original
        assert ProcessCandidateResult.from_payload(pickle.loads(pickle.dumps(payload))) == original
        payload["parameters"]["nested"][1]["value"] = False
        assert original.parameters["nested"][1]["value"] is True
    parameters.clear()
    assert original.parameters
    with pytest.raises(ValueError):
        ProcessCandidateResult("bad", {}, BacktestStatus.FAILED, metrics, None)
    payload = original.to_payload()
    payload["schema_version"] = 99
    with pytest.raises(ValueError):
        ProcessCandidateResult.from_payload(payload)
    with pytest.raises(ValueError):
        MetricsSnapshot(float("nan"), None, .1, .2, .3, 10)


def test_native_config_preserves_all_existing_fields(spec):
    job = make_job(spec)
    job.backtest_config.update(initial_cash=1234., bars_per_year=365., trading_constraint_mode="CASH_ONLY", record_signals=False)
    job.backtest_config["financing"] = {"cash_interest_rate": .01, "borrowing_rate": .02,
        "short_borrow_rate": .03, "day_count_basis": 360.,
        "dividends": [{"instrument": 0, "date": "2024-01-03", "amount_per_unit": .5}]}
    value = native_config(PythonBacktestJob.from_payload(job.to_payload()))
    assert value.initial_cash == 1234. and value.bars_per_year == 365.
    assert value.trading_constraint_mode == bt.TradingConstraintMode.CASH_ONLY
    assert value.record_signals is False
    assert value.financing.cash_interest_rate == .01 and value.financing.borrowing_rate == .02
    assert value.financing.short_borrow_rate == .03 and value.financing.day_count_basis == 360.
    assert value.financing.dividends[0].amount_per_unit == .5


def test_results_keep_input_order_when_second_simulation_finishes_first(spec, tmp_path):
    jobs = [make_job(spec, "slow-first", "OrderedStrategy", {"directory": str(tmp_path), "slow": True}),
            make_job(spec, "fast-second", "OrderedStrategy", {"directory": str(tmp_path), "slow": False})]
    results = ProcessBatchRunner().run(jobs, BatchConfig(max_workers=2), max_pending=2)
    assert [row.candidate_id for row in results] == ["slow-first", "fast-second"]
    assert all(row.status == BacktestStatus.SUCCESS for row in results)
    assert (tmp_path / "fast.done").exists()


def test_loader_preserves_instrument_order_and_rejects_misaligned_dates(spec, tmp_path):
    second = tmp_path / "AAPL.csv"
    second.write_text(Path(spec.files["MSFT"]).read_text())
    data_spec = MarketDataSpec({"AAPL": str(second), "MSFT": spec.files["MSFT"]})
    data = load_market_data(data_spec)
    assert data.instruments == ["AAPL", "MSFT"]
    assert data.num_bars == 16
    job = make_job(data_spec)
    result = ProcessBatchRunner().run([job], BatchConfig(max_workers=1))[0]
    assert result.status == BacktestStatus.SUCCESS
    assert metric_tuple(result.metrics) == metric_tuple(serial_reference(job).metrics)
    second.write_text(second.read_text().replace("2024-01-01", "2023-12-31"))
    with pytest.raises(ValueError, match="not aligned"):
        load_market_data(data_spec)


def test_broken_pool_cleans_up_other_running_worker(spec, tmp_path):
    before = {child.pid for child in multiprocessing.active_children()}
    jobs = [make_job(spec, "crash", "CrashWithPeerStrategy", {"directory": str(tmp_path), "crash": True}),
            make_job(spec, "peer", "CrashWithPeerStrategy", {"directory": str(tmp_path), "crash": False})]
    with pytest.raises(BatchExecutionError) as caught:
        ProcessBatchRunner().run(jobs, BatchConfig(max_workers=2), max_pending=2)
    completed_ids = {row.candidate_id for row in caught.value.completed_results}
    incomplete_ids = set(caught.value.incomplete_ids)
    assert "crash" in incomplete_ids
    assert completed_ids | incomplete_ids == {"crash", "peer"}
    assert not completed_ids & incomplete_ids
    assert len(list(tmp_path.glob("*.ready"))) == 2
    assert {child.pid for child in multiprocessing.active_children()} <= before


def test_submission_failure_preserves_received_results_and_shuts_down(spec, monkeypatch):
    from concurrent.futures import Future
    import backtesting.batch.process_runner as module
    stopped = []
    class FailedSubmissionPool:
        def __init__(self, **kwargs):
            assert kwargs["mp_context"].get_start_method() == "spawn"
            self.calls = 0
        def submit(self, action, payload, profile_path):
            self.calls += 1
            if self.calls == 2:
                raise OSError("cannot start next worker")
            future = Future()
            result = ProcessCandidateResult.success(payload["candidate_id"], payload["parameters"],
                MetricsSnapshot(0., None, 0., 0., 0., 16))
            future.set_result(result.to_payload())
            return future
        def shutdown(self, *, wait, cancel_futures):
            stopped.append((wait, cancel_futures))
    monkeypatch.setattr(module, "ProcessPoolExecutor", FailedSubmissionPool)
    with pytest.raises(BatchExecutionError) as caught:
        ProcessBatchRunner().run([make_job(spec, "first"), make_job(spec, "second")], max_pending=2)
    assert stopped == [(True, True)]
    assert [row.candidate_id for row in caught.value.completed_results] == ["first"]
    assert caught.value.incomplete_ids == ("second",)


def test_parent_interrupt_still_shuts_down_pool(spec, monkeypatch):
    import backtesting.batch.process_runner as module
    stopped = []
    class InterruptedPool:
        def __init__(self, **kwargs):
            pass
        def submit(self, *args):
            raise KeyboardInterrupt()
        def shutdown(self, **kwargs):
            stopped.append(kwargs)
    monkeypatch.setattr(module, "ProcessPoolExecutor", InterruptedPool)
    with pytest.raises(KeyboardInterrupt):
        ProcessBatchRunner().run([make_job(spec)])
    assert stopped == [{"wait": True, "cancel_futures": True}]


def test_result_enums_are_validated_before_serialization():
    with pytest.raises(TypeError, match="status"):
        ProcessCandidateResult("bad", {}, 0, MetricsSnapshot(0., None, 0., 0., 0., 1), None)
    with pytest.raises(TypeError, match="phase"):
        ProcessBacktestError(0, "message", "ValueError", "traceback")
