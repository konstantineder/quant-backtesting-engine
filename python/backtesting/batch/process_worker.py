"""Spawn-importable worker entry points; caches contain only process-local inputs."""
from __future__ import annotations

import cProfile
import csv
from dataclasses import dataclass
import importlib
import os
from pathlib import Path
import pstats
import time
import traceback
from typing import Callable, TypeVar, cast

import numpy as np
from .. import _backtesting as bt
from ..types import StrategyCallback
from .contracts import MarketDataSpec, PythonBacktestJob
from .process_result import MetricsSnapshot, ProcessBacktestError, ProcessCandidateResult

T = TypeVar("T")


@dataclass
class WorkerResources:
    data: bt.HistoricalMarketData
    registry: bt.InstrumentRegistry
    universe: bt.InstrumentUniverse
    initialization_ns: int
    startup_ns: int
    data_load_count: int


_resources: WorkerResources | None = None
_load_count = 0
_initialization_failure: str | None = None


def profile_call(action: Callable[[], T], path: str | None) -> T:
    if path is None:
        return action()
    profiler = cProfile.Profile()
    profiler.enable()
    try:
        return action()
    finally:
        profiler.disable()
        target = Path(path)
        target.parent.mkdir(parents=True, exist_ok=True)
        profiler.dump_stats(str(target))
        for order in ("cumulative", "tottime", "calls"):
            with target.with_name(f"{target.stem}-{order}.txt").open("w") as stream:
                pstats.Stats(profiler, stream=stream).strip_dirs().sort_stats(order).print_stats(40)


def load_market_data(spec: MarketDataSpec) -> bt.HistoricalMarketData:
    dates: list[str] | None = None
    columns: dict[str, list[list[float]]] = {name: [] for name in ("Open", "High", "Low", "Close", "Volume")}
    for instrument, filename in spec.files.items():
        with Path(filename).open(newline="") as stream:
            reader = csv.DictReader(stream)
            if not {"Date", *columns}.issubset(reader.fieldnames or []):
                raise ValueError(f"CSV for {instrument} requires Date/Open/High/Low/Close/Volume columns")
            rows = list(reader)
        if not rows:
            raise ValueError(f"CSV for {instrument} is empty")
        current_dates = [row["Date"] for row in rows]
        if dates is not None and current_dates != dates:
            raise ValueError("CSV instrument date ranges are not aligned")
        dates = current_dates
        for name in columns:
            columns[name].append([float(row[name]) for row in rows])
    # Native construction remains responsible for OHLCV/date validity.
    data = bt.HistoricalMarketData(dates or [], list(spec.files),
        **{name.lower(): np.asarray(values, dtype=float).T for name, values in columns.items()})
    if spec.start_bar != 0 or spec.stop_bar is not None:
        return data.slice(spec.start_bar, data.num_bars if spec.stop_bar is None else spec.stop_bar)
    return data


def initialize_worker(
    data_payload: dict[str, object], 
    profile_directory: str | None = None,
    pool_started_ns: int | None = None
) -> None:
    def initialize() -> None:
        global _resources, _load_count
        start = time.perf_counter_ns()
        data = load_market_data(MarketDataSpec.from_payload(data_payload))
        registry = bt.InstrumentRegistry(data.instruments)
        universe = bt.InstrumentUniverse(data.instruments, registry)
        _load_count += 1
        _resources = WorkerResources(
            data, 
            registry, 
            universe, 
            time.perf_counter_ns() - start,
            start - pool_started_ns if pool_started_ns is not None else 0, _load_count
        )
    global _resources, _initialization_failure
    _resources = None
    _initialization_failure = None
    path = str(Path(profile_directory) / f"worker-{os.getpid()}-init.prof") if profile_directory else None
    try:
        profile_call(initialize, path)
    except MemoryError:
        raise
    except Exception:
        # Report shared-input initialization as an infrastructure exception on
        # the first task, retaining its diagnostic instead of only BrokenPool.
        _initialization_failure = traceback.format_exc()


def native_config(job: PythonBacktestJob) -> bt.BacktestConfig:
    config = job.backtest_config
    finance = cast(dict[str, object], config["financing"])
    payments = cast(list[dict[str, object]], finance["dividends"])
    dividends = [bt.DividendPayment(cast(int, item["instrument"]), cast(str, item["date"]),
                                    cast(float, item["amount_per_unit"])) for item in payments]
    financing = bt.FinancingConfig(
        cast(float, finance["cash_interest_rate"]), cast(float, finance["borrowing_rate"]),
        cast(float, finance["short_borrow_rate"]), cast(float, finance["day_count_basis"]), dividends)
    mode = bt.TradingConstraintMode.__members__[cast(str, config["trading_constraint_mode"])]
    return bt.BacktestConfig(cast(float, config["initial_cash"]), cast(float, config["bars_per_year"]),
                             mode, financing, cast(bool, config["record_signals"]))


def _execute(payload: dict[str, object]) -> dict[str, object]:
    if _resources is None:
        raise RuntimeError("Worker has not been initialized" if _initialization_failure is None
                           else f"Worker input initialization failed:\n{_initialization_failure}")
    resources = _resources
    job = PythonBacktestJob.from_payload(payload)
    start = time.perf_counter_ns()
    phase = bt.BacktestErrorPhase.INITIALIZATION
    diagnostics: dict[str, object] = {
        "worker_pid": os.getpid(),
        "worker_initialization_ns": resources.initialization_ns, 
        "worker_startup_ns": resources.startup_ns,
        "data_load_count": resources.data_load_count
    }
    try:
        factory: object = importlib.import_module(job.strategy.module)
        for attribute in job.strategy.qualname.split("."):
            factory = getattr(factory, attribute)
        if not callable(factory):
            raise TypeError("Strategy factory must be callable")
        strategy = factory(**job.strategy.kwargs)
        if not callable(getattr(strategy, "on_bar", None)):
            raise TypeError("Python strategy requires callable on_bar(context)")
        engine = bt.BacktestEngine(native_config(job))
        execution = bt.ExecutionModel(**job.execution_config)
        diagnostics["candidate_initialization_ns"] = time.perf_counter_ns() - start
        phase = bt.BacktestErrorPhase.EXECUTION
        execution_start = time.perf_counter_ns()
        native = engine.run(cast(StrategyCallback, strategy), resources.universe, resources.data, execution)
        diagnostics["execution_ns"] = time.perf_counter_ns() - execution_start
        metrics = MetricsSnapshot.from_native(native.metrics)
    except MemoryError:
        raise
    except Exception as error:
        diagnostics["candidate_total_ns"] = time.perf_counter_ns() - start
        failure = ProcessBacktestError(phase, str(error), f"{type(error).__module__}.{type(error).__qualname__}", traceback.format_exc())
        return ProcessCandidateResult.failure(job.candidate_id, job.parameters, failure, diagnostics).to_payload()
    diagnostics["candidate_total_ns"] = time.perf_counter_ns() - start
    return ProcessCandidateResult.success(job.candidate_id, job.parameters, metrics, diagnostics).to_payload()


def execute_candidate(payload: dict[str, object], profile_path: str | None = None) -> dict[str, object]:
    return profile_call(lambda: _execute(payload), profile_path)
