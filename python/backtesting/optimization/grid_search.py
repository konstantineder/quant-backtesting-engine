"""Parameter optimization via exhaustive grid search"""
from __future__ import annotations

from dataclasses import dataclass, replace
from types import MappingProxyType
from typing import TypeAlias, Callable, Mapping, Sequence
from .parameter_selection import ParameterSelection
from .parameter_value import ParameterValue
from .parameter_grid import ParameterGrid, ParameterConstraint
from ..batch.batch_runner import BatchResults
from ..batch import BatchJob, ProcessProfileConfig, BatchRunner, PythonBacktestJob, MarketDataSpec
from .._backtesting import (
    HistoricalMarketData, InstrumentUniverse, BatchConfig,
)

from .optimization_result import OptimizationResult

JobFactory: TypeAlias = Callable[
    [str, Mapping[str, ParameterValue]],
    BatchJob,
]

@dataclass(frozen=True)
class GridSearchConfig:
    grid: ParameterGrid
    make_job: JobFactory
    constraints: Sequence[ParameterConstraint] = ()
    candidate_prefix: str = "grid"

    def __post_init__(self) -> None:
        if not isinstance(self.grid, ParameterGrid):
            raise TypeError("grid must be ParameterGrid")
        if not callable(self.make_job):
            raise TypeError("make_job must be callable")
        if not isinstance(self.candidate_prefix, str):
            raise TypeError("candidate_prefix must be a string")
        if not self.candidate_prefix.strip():
            raise ValueError("candidate_prefix must not be blank")
        predicates = tuple(self.constraints)
        if any(not callable(predicate) for predicate in predicates):
            raise TypeError("Each constraint must be callable")
        object.__setattr__(self, "constraints", predicates)

class GridSearch:
    def __init__(self, config: GridSearchConfig) -> None:
        self._validate_config(config)
        self._config = config

    def _validate_config(self, config: GridSearchConfig) -> None:
        if not isinstance(config, GridSearchConfig):
            raise TypeError("config must be GridSearchConfig")

    def make_job(self, candidate_id: str, parameters: Mapping[str, ParameterValue]) -> BatchJob:
        job = self._config.make_job(candidate_id, MappingProxyType(dict(parameters)))
        if not isinstance(job, BatchJob):
            raise TypeError("Factory must return a supported batch job")
        if job.candidate_id != candidate_id:
            raise ValueError(f"Factory must preserve candidate ID {candidate_id!r}")
        return job

    def _get_jobs(self, selection: ParameterSelection) -> tuple[list[BatchJob],dict[str, dict[str, ParameterValue]]]:
        jobs: list[BatchJob] = []
        parameters_by_id: dict[str, dict[str, ParameterValue]] = {}
        for combination in selection.combinations:
            candidate_id = f"{self._config.candidate_prefix}-{combination.index}"
            parameters_by_id[candidate_id] = dict(combination.parameters)
            try:
                job = self.make_job(candidate_id, combination.parameters)
            except Exception as error:
                raise ValueError(
                    f"Job preparation failed for combination {combination.index} "
                    f"({candidate_id})"
                ) from error
            jobs.append(job)

        return jobs, parameters_by_id

    def run(
        self,
        *,
        universe: InstrumentUniverse | None = None,
        data: HistoricalMarketData | None = None,
        batch_config: BatchConfig | None = None,
        max_pending: int | None = None,
        profiling: ProcessProfileConfig | None = None,
        window: tuple[int, int] | None = None,
    ) -> OptimizationResult:
        selection = self._config.grid.select(self._config.constraints)
        jobs, parameters_by_id = self._get_jobs(selection)
        results = self._run_jobs(jobs, universe=universe, data=data, batch_config=batch_config,
                                 max_pending=max_pending, profiling=profiling, window=window)

        return OptimizationResult(
            candidate_results=results,
            parameters_by_id=parameters_by_id,
            total_count=selection.total_count,
            accepted_count=selection.accepted_count,
            skipped_count=selection.skipped_count
        )


    @staticmethod
    def _run_jobs(
        jobs: Sequence[BatchJob], *, universe: InstrumentUniverse | None,
        data: HistoricalMarketData | None, batch_config: BatchConfig | None,
        window: tuple[int, int] | None = None, max_pending: int | None = None,
        profiling: ProcessProfileConfig | None = None,
    ) -> BatchResults:
        if window is not None:
            if not isinstance(data, HistoricalMarketData):
                raise TypeError("Windowed execution requires reference market data")
            start, stop = window
            if type(start) is not int or type(stop) is not int or not 0 <= start < stop <= data.num_bars:
                raise ValueError("Invalid execution window")
            python_jobs = [job for job in jobs if isinstance(job, PythonBacktestJob)]
            if python_jobs:
                if len(python_jobs) != len(jobs):
                    raise ValueError("Mixed Python/native jobs are unsupported")
                if universe is not None and universe.instruments != data.instruments:
                    raise ValueError("Universe order must match optimizer reference data")
                spec = python_jobs[0].data
                if any(job.data.to_payload() != spec.to_payload() for job in python_jobs):
                    raise ValueError("All jobs must share one market data specification")
                if spec.start_bar != 0 or spec.stop_bar is not None:
                    raise ValueError("Optimizer factories must describe the full source dataset")
                from ..batch.process_worker import load_market_data
                import numpy as np
                source = load_market_data(spec)
                if (source.instruments != data.instruments or source.dates != data.dates or
                    any(not np.array_equal(source.ohlcv(i), data.ohlcv(i)) for i in range(len(data.instruments)))):
                    raise ValueError("Process CSV data must match optimizer reference data")
                jobs = [replace(job, data=MarketDataSpec(dict(spec.files), start, stop)) for job in python_jobs]
                universe = None
                data = None
            else:
                data = data.slice(start, stop)
        return BatchRunner().run(jobs=jobs, universe=universe, data=data, config=batch_config,
                                 max_pending=max_pending, profiling=profiling)
