"""PY-001: compare cached serial callbacks with fresh spawn batches."""
import argparse
import csv
import datetime as dt
import hashlib
from pathlib import Path
import statistics
import time

from backtesting.batch import (
    BacktestStatus, BatchConfig, MarketDataSpec, ProcessBatchRunner, ProcessCandidateResult,
    ProcessProfileConfig, PythonBacktestJob, PythonStrategySpec,
)
from backtesting.batch.process_worker import execute_candidate, initialize_worker
from serial_reporting import build_environment, write_csv, write_json
from serial_scenarios import load_snapshot  # Also exposes the example factory module on sys.path.


def metric_values(row):
    value = row.metrics
    return tuple(getattr(value, key) for key in (
        "total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"))


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=root / "examples/data")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--bars", type=int, default=2514)
    parser.add_argument("--instruments", type=int, choices=(1, 3), default=3)
    parser.add_argument("--candidates", type=int, default=8)
    parser.add_argument("--workers", type=int, nargs="+", default=[1, 2])
    parser.add_argument("--samples", type=int, default=3)
    parser.add_argument("--mode", choices=("timing", "python"), default="timing")
    args = parser.parse_args()
    if args.candidates < 1 or args.bars < 20 or args.samples < 3 or any(value < 1 for value in args.workers):
        parser.error("Require positive candidates/workers, at least 20 bars and three samples")
    environment = build_environment()
    if args.mode == "timing" and environment["build_type"] != "Release":
        parser.error("Timing requires the Release native extension; check PYTHONPATH")
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    output = args.output or root / "benchmarks/results/py-001" / f"{stamp}-{args.mode}"
    output.mkdir(parents=True, exist_ok=False)
    write_json(output / "environment.json", environment)
    write_json(output / "configuration.json", {**vars(args), "data": str(args.data.resolve()),
        "output": str(output), "start_method": "spawn", "serial_warmup": 1})
    _, datasets = load_snapshot(args.data, args.instruments, args.bars)
    files = {}
    for entry in datasets:
        source = args.data / entry["file"]
        if args.bars != entry["rows"]:
            directory = output / "data"
            directory.mkdir(exist_ok=True)
            target = directory / entry["file"]
            with source.open() as stream:
                rows = list(csv.DictReader(stream))[:args.bars]
            with target.open("w", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
                writer.writeheader()
                writer.writerows(rows)
        else:
            target = source
        files[entry["ticker"]] = str(target.resolve())
    spec = MarketDataSpec(files)
    write_json(output / "datasets.json", {"sources": datasets, "input_payload": spec.to_payload(),
        "input_sha256": {name: hashlib.sha256(Path(path).read_bytes()).hexdigest() for name, path in files.items()}})
    # The serial baseline uses the same worker function and cached inputs, but no pool.
    initialize_worker(spec.to_payload())
    raw, candidates, initializations = [], [], []
    for name in ("mean", "sma"):
        factory = "PythonMeanReversionStrategy" if name == "mean" else "PythonSmaCrossoverStrategy"
        kwargs = {"window": 20} if name == "mean" else {"short_window": 5, "long_window": 20}
        jobs = [PythonBacktestJob(f"{name}-{i}", PythonStrategySpec("python_strategies", factory, kwargs), spec,
            parameters=kwargs, execution_config={"commission_bps": 1., "slippage_bps": 2.}) for i in range(args.candidates)]
        payloads = [job.to_payload() for job in jobs]
        expected = [ProcessCandidateResult.from_payload(execute_candidate(payload)) for payload in payloads]
        assert all(row.status == BacktestStatus.SUCCESS for row in expected)
        paths = ["serial_cached", *[f"process_{workers}" for workers in dict.fromkeys(args.workers)]]
        samples = args.samples if args.mode == "timing" else 1
        for sample in range(samples):
            order = paths[sample % len(paths):] + paths[:sample % len(paths)]
            for path in order:
                start = time.perf_counter_ns()
                stats = {}
                if path == "serial_cached":
                    result = [ProcessCandidateResult.from_payload(execute_candidate(payload)) for payload in payloads]
                else:
                    workers = int(path.split("_")[1])
                    runner = ProcessBatchRunner()
                    profiling = ProcessProfileConfig(output / "profiles", max_candidates=2) if args.mode == "python" else None
                    result = runner.run(jobs, BatchConfig(max_workers=workers), max_pending=2*workers, profiling=profiling)
                    stats = runner.last_run_diagnostics
                elapsed = time.perf_counter_ns() - start
                assert [row.candidate_id for row in result] == [job.candidate_id for job in jobs]
                assert [metric_values(row) for row in result] == [metric_values(row) for row in expected]
                raw.append({"case": name, "path": path, "sample": sample, "candidates": args.candidates,
                            "bars": args.bars, "instruments": args.instruments, "total_ns": elapsed})
                seen = set()
                for row in result:
                    candidates.append({"case": name, "path": path, "sample": sample,
                                       "candidate_id": row.candidate_id, **row.diagnostics})
                    pid = row.diagnostics["worker_pid"]
                    if path != "serial_cached" and pid not in seen:
                        initializations.append({"case": name, "path": path, "sample": sample, "worker_pid": pid,
                            "startup_ns": row.diagnostics["worker_startup_ns"],
                            "data_initialization_ns": row.diagnostics["worker_initialization_ns"],
                            "data_load_count": row.diagnostics["data_load_count"]})
                        seen.add(pid)
                write_json(output / f"{name}-{path}-{sample}-diagnostics.json", stats)
                print(f"{name}/{path}: {elapsed / 1e6:.2f} ms", flush=True)
    write_csv(output / "raw_measurements.csv", raw)
    write_csv(output / "candidate_measurements.csv", candidates)
    write_csv(output / "worker_initializations.csv", initializations)
    grouped = {}
    for row in raw:
        grouped.setdefault((row["case"], row["path"]), []).append(row["total_ns"])
    summary = [{"case": case, "path": path, "median_ms": statistics.median(values) / 1e6,
                "min_ms": min(values) / 1e6, "max_ms": max(values) / 1e6}
               for (case, path), values in grouped.items()]
    write_csv(output / "summary.csv", summary)
    report = ["# PY-001 process baseline", "", f"Mode: {args.mode}; {args.candidates} candidates, {args.bars} bars, {args.instruments} slots.",
        "serial_cached uses the same candidate function, with parent data already initialized.",
        "process_N is end-to-end including pool startup, imports, per-worker data initialization,",
        "payload/result transport and shutdown. It creates a fresh spawn pool each sample.",
        "worker_startup_ns measures pool-construction-to-initializer-entry latency (spawn/import/scheduling),",
        "not isolated OS process creation. Worker initialization and candidate execution are recorded separately.",
        "Summed worker durations are not parallel wall-clock time; small batches can be slower than serial.",
        "Profile mode has overhead and is not the regular timing baseline; native callback frames may be incomplete.", "",
        "| Strategy | Path | Median ms/batch |", "|---|---|---:|"]
    for row in summary:
        report.append(f"| {row['case']} | {row['path']} | {row['median_ms']:.2f} |")
    (output / "report.md").write_text("\n".join(report) + "\n")
    print(output, flush=True)


if __name__ == "__main__":
    main()
