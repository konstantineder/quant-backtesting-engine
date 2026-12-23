"""PAR-000: one serial workload entry point for timing, memory and profiling."""
import argparse
import cProfile
import datetime as dt
import gc
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

from serial_reporting import (build_environment, memory_usage, profile_reports,
                              summarize, write_csv, write_json)
from serial_scenarios import Scenario, Workload, load_snapshot


BACKENDS = ("native", "graph", "python")


def repeat(action, count):
    # Include native result destruction; retain no history between repetitions.
    for _ in range(count):
        value = action()
        del value


def actions_for(workload, backend):
    actions = {"initialize": lambda: workload.construct_strategy(backend),
               "backtest": lambda: workload.run(backend)}
    if backend == "graph":
        actions["build_compile"] = workload.compile_plan
    return actions


def measure(workload, backends, repetitions, samples, warmup):
    actions = {backend: actions_for(workload, backend) for backend in backends}
    for phases in actions.values():
        for action in phases.values():
            repeat(action, warmup)
    rows = []
    for sample in range(samples):
        # Rotate execution order to avoid consistently favoring the first path.
        order = backends[sample % len(backends):] + backends[:sample % len(backends)]
        for backend in order:
            for phase, action in actions[backend].items():
                start = time.perf_counter_ns()
                repeat(action, repetitions)
                elapsed = time.perf_counter_ns() - start
                rows.append({"scenario": workload.scenario.name, "backend": backend, "phase": phase,
                             "bars": workload.scenario.bars, "instruments": workload.scenario.instruments,
                             "sample": sample, "repetitions": repetitions, "total_ns": elapsed})
    return rows


def memory_worker(scenario, backend, directory):
    """One clean subprocess per case: high-water RSS is not shared across cases."""
    points = {"imported": memory_usage()}
    data, _ = load_snapshot(directory, scenario.instruments, scenario.bars)
    points["data_loaded"] = memory_usage()
    workload = Workload(scenario, data)
    points["shared_setup"] = memory_usage()
    strategy = workload.construct_strategy(backend)
    points["policy_initialized"] = memory_usage()
    result = workload.engine.run(strategy, workload.universe, data, workload.execution)
    points["result_retained"] = memory_usage()
    final_equity = result.final_valuation.equity
    del result, strategy
    gc.collect()
    points["result_released"] = memory_usage()
    return {"scenario": scenario.name, "backend": backend, "bars": scenario.bars,
            "instruments": scenario.instruments, "points": points, "final_equity": final_equity}


class CallbackProbe:
    """Explicit wall-time/count probe for callbacks across the pybind GIL boundary.

    This is profiling-only instrumentation. It never replaces engine accounting.
    Counts also reveal incomplete cProfile callback coverage on some runtimes.
    """
    def __init__(self):
        self.calls = 0
        self.total_ns = 0

    def wrap(self, strategy):
        probe = self

        class MeasuredCallback:
            def on_bar(self, context):
                start = time.perf_counter_ns()
                try:
                    return strategy.on_bar(context)
                finally:
                    probe.total_ns += time.perf_counter_ns() - start
                    probe.calls += 1

        return MeasuredCallback()


def profile_action(action, repetitions, directory, name):
    profiler = cProfile.Profile()
    try:
        profiler.runcall(repeat, action, repetitions)
    finally:
        profile_reports(profiler, directory, name)
    return profiler


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=root / "examples/data")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--mode", choices=("timing", "python", "native", "memory"), default="timing")
    parser.add_argument("--backends", nargs="+", choices=BACKENDS, default=list(BACKENDS))
    parser.add_argument("--strategies", nargs="+", choices=("mean", "sma"), default=["mean", "sma"])
    parser.add_argument("--bars", nargs="+", type=int, default=[252, 2514])
    parser.add_argument("--instruments", nargs="+", type=int, choices=(1, 3), default=[1, 3])
    parser.add_argument("--window", type=int, default=20)
    parser.add_argument("--repetitions", type=int, default=5)
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--warmup", type=int, default=2)
    parser.add_argument("--worker", type=int, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.repetitions < 1 or args.samples < 3 or args.warmup < 1:
        parser.error("Require positive repetitions/warmup and at least three samples")
    if args.window <= 5 or any(bars < args.window for bars in args.bars):
        parser.error("Require window > 5 and at least window bars")
    scenarios = [Scenario(strategy, bars, count, args.window)
                 for strategy in dict.fromkeys(args.strategies)
                 for bars in dict.fromkeys(args.bars) for count in dict.fromkeys(args.instruments)]
    backends = list(dict.fromkeys(args.backends))
    jobs = [(scenario, backend) for scenario in scenarios for backend in backends]
    if args.worker is not None:
        if not 0 <= args.worker < len(jobs):
            parser.error("Invalid memory-worker index")
        scenario, backend = jobs[args.worker]
        print(json.dumps(memory_worker(scenario, backend, args.data)))
        return
    environment = build_environment()
    if args.mode in ("timing", "memory") and environment["build_type"] != "Release":
        parser.error("Timing/memory baselines require the Release extension; check PYTHONPATH")
    if args.mode == "native" and environment["build_type"] != "RelWithDebInfo":
        parser.error("Native profiling requires the RelWithDebInfo extension; check PYTHONPATH")
    run_id = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%S.%fZ")
    output = args.output or root / "benchmarks/results/par-000" / f"{run_id}-{args.mode}"
    # Refuse accidental overwrite of an earlier baseline or profile.
    output.mkdir(parents=True, exist_ok=False)
    configuration = {"run_id": run_id, "mode": args.mode, "data": str(args.data.resolve()),
                     "repetitions": args.repetitions, "samples": args.samples, "warmup": args.warmup,
                     "scenarios": [scenario.__dict__ for scenario in scenarios], "backends": backends,
                     "costs": {"commission_bps": 1., "slippage_bps": 2.},
                     "result_collection": "full, record_signals=True", "gc_enabled": gc.isenabled(),
                     "invocation": sys.argv, "execution": "serial BacktestEngine.run",
                     "snapshot_manifest_sha256": hashlib.sha256((args.data / "manifest.json").read_bytes()).hexdigest()}
    write_json(output / "environment.json", environment)
    write_json(output / "configuration.json", configuration)
    if args.mode == "memory":
        measurements = []
        for index, (scenario, backend) in enumerate(jobs):
            command = [sys.executable, str(Path(__file__).resolve()), "--mode", "memory",
                       "--worker", str(index), "--data", str(args.data.resolve()),
                       "--window", str(args.window), "--backends", *backends,
                       "--strategies", *args.strategies, "--bars", *map(str, args.bars),
                       "--instruments", *map(str, args.instruments)]
            completed = subprocess.run(command, check=True, capture_output=True, text=True)
            measurements.append(json.loads(completed.stdout))
            print(f"memory: {scenario.name}/{backend}", flush=True)
        write_json(output / "memory.json", measurements)
        write_csv(output / "memory.csv", [{"scenario": row["scenario"], "backend": row["backend"],
                  "point": point, **values} for row in measurements for point, values in row["points"].items()])
        print(output, flush=True)
        return
    rows, validations, snapshots = [], {}, {}
    for scenario in scenarios:
        data, metadata = load_snapshot(args.data, scenario.instruments, scenario.bars)
        workload = Workload(scenario, data)
        validations[scenario.name] = workload.validate()
        snapshots[scenario.name] = metadata
        if args.mode == "timing":
            rows.extend(measure(workload, backends, args.repetitions, args.samples, args.warmup))
        else:
            for backend in backends:
                for phase, action in actions_for(workload, backend).items():
                    repeat(action, args.warmup)
                    if args.mode == "python":
                        name = f"{scenario.name}-{backend}-{phase}"
                        probe = None
                        if backend == "python" and phase == "backtest":
                            probe = CallbackProbe()
                            def action():
                                strategy = probe.wrap(workload.construct_strategy("python"))
                                return workload.engine.run(strategy, workload.universe, workload.data, workload.execution)
                        profiler = profile_action(action, args.repetitions, output / "profiles", name)
                        if probe is not None:
                            observed = sum(stat.callcount for stat in profiler.getstats()
                                           if not isinstance(stat.code, str) and stat.code.co_name == "on_bar"
                                           and stat.code.co_filename.endswith("python_strategies.py"))
                            write_json(output / "profiles" / f"{name}-callback-coverage.json",
                                       {"expected_callbacks": scenario.bars * args.repetitions,
                                        "measured_callbacks": probe.calls, "callback_wall_ns": probe.total_ns,
                                        "cprofile_on_bar_calls": observed,
                                        "cprofile_callback_coverage_complete": observed == probe.calls,
                                        "limitation": "GIL transitions may hide callback frames from cProfile; use the explicit probe for counts/time and a native sampler for C++."})
                            if probe.calls != scenario.bars * args.repetitions:
                                raise RuntimeError("Callback probe did not observe every bar")
                    else:
                        # External perf/Instruments samples the same actions.
                        repeat(action, args.repetitions)
        print(f"{args.mode}: {scenario.name}", flush=True)
    write_json(output / "validation.json", validations)
    write_json(output / "datasets.json", snapshots)
    if rows:
        write_csv(output / "raw_measurements.csv", rows)
        summary = summarize(rows)
        write_csv(output / "summary.csv", summary)
        lines = ["# PAR-000 serial performance baseline", "", f"Build: {environment['build_type']}; {environment['compiler']}",
                 f"Host: {environment['system']}; {environment['machine']}", "",
                 "Full native results, fresh policy per backtest; setup/import/data loading excluded.",
                 "Initialization measures policy creation/destruction; graph build/compile is measured separately.",
                 "Graph SMA may emit an initial flat target; other results are checked exactly.",
                 "All extra universe slots are valued and included in targets but trade only the first instrument.", "",
                 "| Scenario | Backend | Phase | Median ms/op | ns/bar | Ops/s |",
                 "|---|---|---|---:|---:|---:|"]
        for row in summary:
            per_bar = "—" if row["median_ns_per_bar"] is None else f"{row['median_ns_per_bar']:.1f}"
            lines.append(f"| {row['scenario']} | {row['backend']} | {row['phase']} | "
                         f"{row['median_ns_per_backtest']/1e6:.4f} | {per_bar} | {row['operations_per_second']:.1f} |")
        (output / "report.md").write_text("\n".join(lines) + "\n")
    print(output, flush=True)


if __name__ == "__main__":
    main()
