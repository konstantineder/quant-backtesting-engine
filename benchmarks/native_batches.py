"""PAR-003: serial Python calls versus one native batch, using PAR-000 workloads."""
import argparse
import cProfile
import datetime as dt
from pathlib import Path
import statistics
import time

from backtesting.batch import BatchConfig, GraphJob, MeanReversionJob, NativeBatchRunner, SmaCrossoverJob
from serial_reporting import build_environment, profile_reports, write_csv, write_json
from serial_scenarios import Scenario, Workload, load_snapshot


def metric_values(value):
    return tuple(getattr(value, key) for key in (
        "total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"))


def make_jobs(workload, backend, count):
    jobs = []
    for i in range(count):
        kwargs = {"config": workload.engine.config, "execution_model": workload.execution}
        if backend == "graph":
            job = GraphJob(str(i), workload.plan, **kwargs)
        elif workload.scenario.strategy == "mean":
            job = MeanReversionJob(str(i), 0, workload.scenario.window, 2., .5, **kwargs)
        else:
            job = SmaCrossoverJob(str(i), 0, 5, workload.scenario.window, **kwargs)
        jobs.append(job)
    return jobs


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=root / "examples/data")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--candidates", type=int, default=32)
    parser.add_argument("--bars", type=int, default=2514)
    parser.add_argument("--instruments", type=int, choices=(1, 3), default=3)
    parser.add_argument("--workers", type=int, nargs="+", default=[1, 2, 4])
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--mode", choices=("timing", "python"), default="timing")
    args = parser.parse_args()
    if args.candidates < 1 or args.samples < 3 or args.bars < 20 or any(worker < 1 for worker in args.workers):
        parser.error("Require positive candidates/workers, at least 20 bars and three samples")
    environment = build_environment()
    if args.mode == "timing" and environment["build_type"] != "Release":
        parser.error("Timing requires a Release extension; check PYTHONPATH")
    run_id = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    output = args.output or root / "benchmarks/results/par-003" / f"{run_id}-{args.mode}"
    output.mkdir(parents=True, exist_ok=False)
    write_json(output / "environment.json", environment)
    write_json(output / "configuration.json", {**vars(args), "data": str(args.data.resolve()),
        "output": str(output), "run_id": run_id, "warmup": 2})
    data, datasets = load_snapshot(args.data, args.instruments, args.bars)
    write_json(output / "datasets.json", datasets)
    runner = NativeBatchRunner()
    rows = []
    for strategy in ("mean", "sma"):
        workload = Workload(Scenario(strategy, args.bars, args.instruments), data)
        workload.validate()
        for backend in ("native", "graph"):
            jobs = make_jobs(workload, backend, args.candidates)
            def serial():
                return [metric_values(workload.run(backend).metrics) for _ in range(args.candidates)]
            expected = serial()
            actions = {"serial_calls": serial, "job_creation": lambda: make_jobs(workload, backend, args.candidates)}
            for workers in dict.fromkeys(args.workers):
                config = BatchConfig(max_workers=workers)
                def batch(config=config):
                    return [metric_values(row.metrics) for row in runner.run(jobs, workload.universe, data, config)]
                assert batch() == expected
                actions[f"batch_{workers}"] = batch
            for action in actions.values():
                action()
                action()
            case = f"{strategy}-{backend}"
            if args.mode == "python":
                for name, action in actions.items():
                    profiler = cProfile.Profile()
                    try:
                        profiler.runcall(action)
                    finally:
                        profile_reports(profiler, output / "profiles", f"{case}-{name}")
            else:
                for sample in range(args.samples):
                    names = list(actions)
                    order = names[sample % len(names):] + names[:sample % len(names)]
                    for name in order:
                        start = time.perf_counter_ns()
                        result = actions[name]()
                        del result
                        elapsed = time.perf_counter_ns() - start
                        rows.append({"case": case, "path": name, "sample": sample, "candidates": args.candidates,
                                     "bars_per_candidate": args.bars, "instruments": args.instruments, "total_ns": elapsed})
            print(case, flush=True)
    if rows:
        write_csv(output / "raw_measurements.csv", rows)
        grouped = {}
        for row in rows:
            grouped.setdefault((row["case"], row["path"]), []).append(row["total_ns"])
        summary = [{"case": case, "path": path, "median_batch_ms": statistics.median(values) / 1e6,
                    "min_batch_ms": min(values) / 1e6, "max_batch_ms": max(values) / 1e6,
                    "ns_per_candidate": statistics.median(values) / args.candidates}
                   for (case, path), values in grouped.items()]
        write_csv(output / "summary.csv", summary)
        report = ["# PAR-003 native batch binding measurements", "",
            f"{args.candidates} candidates, {args.bars} bars each, {args.instruments} universe slots; Release build.",
            "Same PAR-000 scenarios, two warmups, rotated measurement order. No Python per-bar callbacks.",
            "serial_calls and batch_N include execution, conversion of metric fields, and result destruction.",
            "job_creation is separate, excluded from execution paths. Batch argument conversion and result export",
            "are included in batch_N; they are not isolated from C++ compute/wait time by this measurement.",
            "Backtests trade the first instrument; all slots participate in valuation. Returned histories are not retained.",
            "cProfile is a separate mode and cannot attribute aggregate native time to C++ hotspots.", "",
            "| Case | Path | Median ms/batch | ns/candidate |", "|---|---|---:|---:|"]
        for row in summary:
            report.append(f"| {row['case']} | {row['path']} | {row['median_batch_ms']:.3f} | {row['ns_per_candidate']:.0f} |")
        (output / "report.md").write_text("\n".join(report) + "\n")
    print(output, flush=True)


if __name__ == "__main__":
    main()
