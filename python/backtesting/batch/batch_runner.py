"""Central dispatch to native and spawn-process batch execution."""
from __future__ import annotations

from typing import Sequence, TypeAlias, cast

from .._backtesting import BatchBackend, BatchConfig, InstrumentUniverse, HistoricalMarketData, CandidateResult, NativeBatchRunner
from .contracts import PythonBacktestJob
from .process_result import ProcessCandidateResult
from .process_runner import ProcessProfileConfig, ProcessBatchRunner
from .backtest_job import BatchJob
from .._backtesting import MeanReversionJob, SmaCrossoverJob, StatefulSmaCrossoverJob, GraphJob

NativeJobs: TypeAlias = (
    Sequence[MeanReversionJob] | Sequence[SmaCrossoverJob]
    | Sequence[StatefulSmaCrossoverJob] | Sequence[GraphJob]
)
_NATIVE_TYPES = (MeanReversionJob, SmaCrossoverJob, StatefulSmaCrossoverJob, GraphJob)

BatchResults: TypeAlias = (
    list[CandidateResult] | list[ProcessCandidateResult]
)

class BatchRunner:
    def _resolve_backend(self, jobs: Sequence[BatchJob], config: BatchConfig) -> BatchBackend | None:
        if not jobs:
            return None

        all_python = all(isinstance(job, PythonBacktestJob) for job in jobs)
        all_native = not any(isinstance(job, PythonBacktestJob) for job in jobs)
        match config.backend:
            case BatchBackend.AUTO:
                if (all_native): return BatchBackend.NATIVE
                if (all_python): return BatchBackend.PROCESS
                raise ValueError("Mixed strategies kinds cannot be resolved for parallel execution")
            case BatchBackend.NATIVE:
                if (all_native): return BatchBackend.NATIVE
                if (all_python): raise ValueError("Python strategies cannot be executed in native mode")
                raise ValueError("Mixed strategies kinds cannot be resolved for parallel execution")
            case BatchBackend.PROCESS:
                if (all_python): return BatchBackend.PROCESS
                if (all_native): raise ValueError("Native strategies cannot be executed in process mode")
                raise ValueError("Mixed strategies kinds cannot be resolved for parallel execution")
        raise ValueError("Unknown batch backend")

    def run(
        self,
        jobs: Sequence[BatchJob],
        *,
        universe: InstrumentUniverse | None = None,
        data: HistoricalMarketData | None = None,
        config: BatchConfig | None = None,
        max_pending: int | None = None,
        profiling: ProcessProfileConfig | None = None,
    ) -> BatchResults:
        if config is not None and not isinstance(config, BatchConfig):
            raise TypeError("config must be BatchConfig")
        cfg = BatchConfig() if config is None else BatchConfig(config.backend, config.max_workers)
        if max_pending is not None and (type(max_pending) is not int or max_pending <= 0):
            raise ValueError("max_pending must be a positive integer")
        if profiling is not None and not isinstance(profiling, ProcessProfileConfig):
            raise TypeError("profiling must be ProcessProfileConfig")
        if isinstance(jobs, (str, bytes, bytearray)):
            raise TypeError("jobs must be a sequence of batch jobs")
        jobs = tuple(jobs)
        if any(not isinstance(job, (*_NATIVE_TYPES, PythonBacktestJob)) for job in jobs):
            raise TypeError("Unsupported batch job type")
        ids = [job.candidate_id for job in jobs]
        if len(set(ids)) != len(ids):
            raise ValueError("Duplicate candidate ID")
        resolved_backend = self._resolve_backend(jobs, cfg)
        option_backend = cfg.backend if resolved_backend is None else resolved_backend
        if option_backend == BatchBackend.NATIVE and (max_pending is not None or profiling is not None):
            raise ValueError("max_pending and profiling require the process backend")
        if resolved_backend is None:
            return []

        match resolved_backend:
            case BatchBackend.NATIVE:
                if not isinstance(universe, InstrumentUniverse) or not isinstance(data, HistoricalMarketData):
                    raise TypeError("Native jobs require universe and data")
                if any(type(job) is not type(jobs[0]) for job in jobs):
                    raise TypeError("Native batches require one concrete job type")
                return NativeBatchRunner().run(
                    jobs=cast(NativeJobs, jobs),
                    universe=universe,
                    data=data,
                    config=cfg
                )
            case BatchBackend.PROCESS:
                if universe is not None or data is not None:
                    raise ValueError("Python jobs use MarketDataSpec; omit universe and data")
                return ProcessBatchRunner().run(
                    jobs=cast(Sequence[PythonBacktestJob], jobs),
                    config=cfg,
                    max_pending=max_pending,
                    profiling=profiling
                )
        raise ValueError("Unknown batch backend")
