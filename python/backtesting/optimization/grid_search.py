"""Parameter optimization via exhaustive grid search"""
from __future__ import annotations

from dataclasses import dataclass
from types import MappingProxyType
from typing import TypeAlias, Callable, Mapping, Sequence
from .parameter_selection import ParameterSelection
from .parameter_value import ParameterValue
from .parameter_grid import ParameterGrid, ParameterConstraint
from ..batch import BatchJob, ProcessProfileConfig, BatchRunner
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
    ) -> OptimizationResult:
        selection = self._config.grid.select(self._config.constraints)
        jobs, parameters_by_id = self._get_jobs(selection)
        results = BatchRunner().run(
            jobs=jobs,
            universe=universe,
            data=data,
            config=batch_config,
            max_pending=max_pending,
            profiling=profiling
        )

        return OptimizationResult(
            candidate_results=results,
            parameters_by_id=parameters_by_id,
            total_count=selection.total_count,
            accepted_count=selection.accepted_count,
            skipped_count=selection.skipped_count
        )

