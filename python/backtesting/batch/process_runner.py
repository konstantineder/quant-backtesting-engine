"""Bounded spawn-based execution. Only primitive job/result payloads are submitted."""
from __future__ import annotations

from concurrent.futures import FIRST_COMPLETED, Future, ProcessPoolExecutor, wait
from dataclasses import dataclass
import json
import multiprocessing
import os
from pathlib import Path
import time
from typing import Sequence
import uuid

from .._backtesting import BatchBackend, BatchConfig
from .contracts import PythonBacktestJob, _mapping
from .process_result import ProcessCandidateResult
from .process_worker import execute_candidate, initialize_worker, profile_call


@dataclass(frozen=True)
class ProcessProfileConfig:
    output_directory: str | Path
    max_candidates: int = 10
    profile_initialization: bool = True
    profile_main: bool = True

    def __post_init__(self) -> None:
        if type(self.max_candidates) is not int or self.max_candidates < 0:
            raise ValueError("max_candidates must be a nonnegative integer")
        if type(self.profile_initialization) is not bool or type(self.profile_main) is not bool:
            raise TypeError("Profiling switches must be bools")
        if not isinstance(self.output_directory, (str, Path)) or not str(self.output_directory):
            raise ValueError("output_directory must be a nonempty path")


class BatchExecutionError(RuntimeError):
    """Fatal infrastructure failure; no candidate is silently retried or invented."""
    def __init__(self, message: str, completed_results: Sequence[ProcessCandidateResult], incomplete_ids: Sequence[str]):
        super().__init__(message)
        self.completed_results = tuple(completed_results)
        self.incomplete_ids = tuple(incomplete_ids)


def _available_cpus() -> int:
    # Python 3.13 offers a process-aware estimate; older supported versions fall
    # back to affinity/CPU count. This is not a full cgroup bandwidth detector.
    process_count = getattr(os, "process_cpu_count", None)
    count: object = process_count() if callable(process_count) else os.cpu_count()
    result = count if isinstance(count, int) and count > 0 else 1
    if hasattr(os, "sched_getaffinity"):
        try:
            result = min(result, max(1, len(os.sched_getaffinity(0))))
        except OSError:
            pass
    return result


class ProcessBatchRunner:
    def __init__(self) -> None:
        self._last_run_diagnostics: dict[str, object] = {}

    @property
    def last_run_diagnostics(self) -> dict[str, object]:
        return _mapping(self._last_run_diagnostics, "diagnostics")

    def run(
        self, 
        jobs: Sequence[PythonBacktestJob], 
        config: BatchConfig | None = None, 
        *,
        max_pending: int | None = None, 
        profiling: ProcessProfileConfig | None = None
    ) -> list[ProcessCandidateResult]:
        start = time.perf_counter_ns()
        if config is not None and not isinstance(config, BatchConfig):
            raise TypeError("config must be BatchConfig")
        cfg = BatchConfig() if config is None else BatchConfig(config.backend, config.max_workers)
        if max_pending is not None and (type(max_pending) is not int or max_pending <= 0):
            raise ValueError("max_pending must be a positive integer")
        if profiling is not None and not isinstance(profiling, ProcessProfileConfig):
            raise TypeError("profiling must be ProcessProfileConfig")
        if isinstance(jobs, (str, bytes, bytearray)):
            raise TypeError("jobs must be a sequence of PythonBacktestJob")
        snapshots = []
        ids: set[str] = set()
        for job in jobs:
            if not isinstance(job, PythonBacktestJob):
                raise TypeError("ProcessBatchRunner accepts only PythonBacktestJob descriptions")
            snapshot = PythonBacktestJob.from_payload(job.to_payload())
            if snapshot.candidate_id in ids:
                raise ValueError(f"Duplicate candidate ID: {snapshot.candidate_id}")
            ids.add(snapshot.candidate_id)
            snapshots.append(snapshot)
        if not snapshots:
            self._last_run_diagnostics = {"worker_count": 0, "submitted": 0, "completed": 0, "peak_pending": 0,
                                          "elapsed_ns": time.perf_counter_ns() - start}
            return []
        if cfg.backend == BatchBackend.NATIVE:
            raise ValueError("Native backend is incompatible with Python process jobs")
        data_payload = snapshots[0].data.to_payload()
        if any(job.data.to_payload() != data_payload for job in snapshots[1:]):
            raise ValueError("All jobs must share the same ordered MarketDataSpec")
        for filename in snapshots[0].data.files.values():
            if not Path(filename).is_file():
                raise ValueError(f"Shared market CSV does not exist: {filename}")
        workers = min(len(snapshots), cfg.max_workers if cfg.max_workers is not None else _available_cpus())
        limit = max_pending if max_pending is not None else 2 * workers
        payloads = [job.to_payload() for job in snapshots]
        batch_id = uuid.uuid4().hex
        profile_directory: Path | None = None
        if profiling is not None:
            profile_directory = Path(profiling.output_directory).absolute() / batch_id
            profile_directory.mkdir(parents=True, exist_ok=False)
            (profile_directory / "candidates.json").write_text(json.dumps({
                "batch_id": batch_id, "candidates": [{"index": i, "candidate_id": job.candidate_id,
                    "profiled": i < profiling.max_candidates} for i, job in enumerate(snapshots)],
                "limitation": "cProfile may omit callback frames across pybind/GIL transitions; native internals require a sampler."
            }, indent=2) + "\n")
        stats: dict[str, object] = {
            "batch_id": batch_id,
            "worker_count": workers,
            "max_pending": limit,
            "submitted": 0,
            "completed": 0,
            "peak_pending": 0,
            "start_method": "spawn"
        }
        initialization_profiles = str(profile_directory) if profile_directory is not None and profiling is not None and profiling.profile_initialization else None
        main_profile = str(profile_directory / "main.prof") if profile_directory is not None and profiling is not None and profiling.profile_main else None
        try:
            return profile_call(lambda: self._run_pool(payloads, data_payload, workers, limit, stats,
                                profile_directory, profiling, initialization_profiles), main_profile)
        finally:
            stats["elapsed_ns"] = time.perf_counter_ns() - start
            self._last_run_diagnostics = stats

    @staticmethod
    def _run_pool(
        payloads: list[dict[str, object]],
        data_payload: dict[str, object],
        workers: int,
        limit: int,
        stats: dict[str, object],
        profile_directory: Path | None,
        profiling: ProcessProfileConfig | None,
        initialization_profiles: str | None
    ) -> list[ProcessCandidateResult]:
        slots: list[ProcessCandidateResult | None] = [None] * len(payloads)
        pending: dict[Future[dict[str, object]], int] = {}
        next_index = 0
        peak = 0
        completed_count = 0
        pool: ProcessPoolExecutor | None = None
        failure: BaseException | None = None

        def receive(future: Future[dict[str, object]], index: int) -> None:
            nonlocal completed_count
            result = ProcessCandidateResult.from_payload(future.result())
            if result.candidate_id != payloads[index]["candidate_id"] or result.parameters != payloads[index]["parameters"]:
                raise ValueError("Worker result does not match submitted candidate metadata")
            slots[index] = result
            completed_count += 1
            stats["completed"] = completed_count

        try:
            pool = ProcessPoolExecutor(
                max_workers=workers,
                mp_context=multiprocessing.get_context("spawn"),
                initializer=initialize_worker,
                initargs=(data_payload, initialization_profiles)
            )
            while next_index < len(payloads) or pending:
                while next_index < len(payloads) and len(pending) < limit:
                    profile_path = (
                        str(profile_directory / f"candidate-{next_index}.prof")
                        if profile_directory is not None and profiling is not None
                        and next_index < profiling.max_candidates else None
                    )
                    future = pool.submit(execute_candidate, payloads[next_index], profile_path)
                    pending[future] = next_index
                    next_index += 1
                    peak = max(peak, len(pending))
                    stats["submitted"] = next_index
                    stats["peak_pending"] = peak
                done, _ = wait(pending, return_when=FIRST_COMPLETED)
                for future in done:
                    index = pending[future]
                    receive(future, index)
                    del pending[future]
        except BaseException as error:
            # Catch control-flow exceptions only to guarantee cleanup, then preserve them.
            failure = error
        finally:
            if pool is not None:
                try:
                    pool.shutdown(wait=True, cancel_futures=True)
                except BaseException as error:
                    if failure is None:
                        failure = error
        if failure is not None:
            # Recover confirmed completions after shutdown, without retaining every
            # historical future or inventing results for cancelled/unsubmitted work.
            for future, index in pending.items():
                if slots[index] is None and future.done() and not future.cancelled():
                    try:
                        receive(future, index)
                    except BaseException:
                        pass
            if isinstance(failure, (KeyboardInterrupt, SystemExit)):
                raise failure
            completed = [result for result in slots if result is not None]
            incomplete = [str(payloads[i]["candidate_id"]) for i, result in enumerate(slots) if result is None]
            raise BatchExecutionError(f"Process batch infrastructure failed: {failure}", completed, incomplete) from failure
        if any(result is None for result in slots):
            raise RuntimeError("Process batch completed without a result for every candidate")
        return [result for result in slots if result is not None]
