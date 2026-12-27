"""Verify the frozen Yahoo snapshot, run native benchmarks, and record the host."""
import argparse
import csv
import datetime as dt
import errno
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys


def default_executable(root):
    # Host and container share sources, but cannot share native binaries.
    build = "build-container" if sys.platform == "linux" else "build-python"
    return root / build / "time_series_benchmark"


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, default=default_executable(root))
    parser.add_argument("--data", type=Path, default=root / "benchmarks/data")
    parser.add_argument("--output", type=Path, default=root / "benchmarks/results")
    parser.add_argument("--batch", type=int, default=100)
    args = parser.parse_args()
    manifest_path = args.data / "manifest.json"
    manifest = json.loads(manifest_path.read_text())
    for dataset in manifest["datasets"]:
        path = args.data / dataset["file"]
        if hashlib.sha256(path.read_bytes()).hexdigest() != dataset["sha256"]:
            raise ValueError(f"Snapshot checksum mismatch: {path}")
        with path.open() as stream:
            rows = list(csv.DictReader(stream))
        if len(rows) != dataset["rows"] or rows[0]["Date"] != dataset["first"] or rows[-1]["Date"] != dataset["last"]:
            raise ValueError("Manifest and CSV range disagree")
        if (len(rows) < 2400 or (dt.date.fromisoformat(rows[-1]["Date"]) -
                               dt.date.fromisoformat(rows[0]["Date"])).days < 10 * 365 - 7):
            raise ValueError("Snapshot does not cover ten calendar years")
    args.output.mkdir(parents=True, exist_ok=True)
    command = [str(args.executable.resolve()), str(args.data.resolve()), str(args.output.resolve()), str(args.batch)]
    try:
        subprocess.run(command, check=True)
    except OSError as error:
        if error.errno not in (errno.ENOENT, errno.ENOEXEC, errno.EACCES):
            raise
        parser.error(
            f"Cannot execute benchmark {args.executable}: {error.strerror}. "
            "Build it inside the current OS/container with "
            f"`cmake -S {root} -B {args.executable.resolve().parent} -DBUILD_BENCHMARKS=ON` "
            f"and `cmake --build {args.executable.resolve().parent} --target time_series_benchmark`, "
            "or select a compatible binary using --executable."
        )
    host = {"recorded_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
            "system": platform.platform(), "machine": platform.machine(),
            "processor": platform.processor(), "python": sys.version,
            "command": command, "dataset_manifest_sha256": hashlib.sha256(manifest_path.read_bytes()).hexdigest()}
    if sys.platform == "darwin":
        for name in ("machdep.cpu.brand_string", "hw.memsize", "hw.ncpu"):
            result = subprocess.run(["sysctl", "-n", name], capture_output=True, text=True)
            if result.returncode == 0:
                host[name] = result.stdout.strip()
    (args.output / "host.json").write_text(json.dumps(host, indent=2) + "\n")
    native = json.loads((args.output / "native_environment.json").read_text())
    with (args.output / "measurements.csv").open() as stream:
        rows = list(csv.DictReader(stream))
    report = ["# TS-001.P.1: measured Yahoo Finance benchmark results", "",
              f"Recorded: {host['recorded_utc']}", "",
              f"Host: {host.get('machdep.cpu.brand_string', host['machine'])}; {host['system']}.",
              f"Compiler: {native['compiler']}; {native['build_type']} build.", "",
              f"Seven samples after one untimed warm-up; batch={args.batch}. Preparation and data loading are excluded.",
              "For kernels, an operation is one update; for graphs and backtests, one bar across the complete universe.",
              "For compile and runtime initialization, an operation is one compile or one initialization plus destruction.", "",
              "| Yahoo ticker | First | Last | Daily bars |", "|---|---|---|---:|"]
    for entry in manifest["datasets"]:
        report.append(f"| {entry['ticker']} | {entry['first']} | {entry['last']} | {entry['rows']} |")
    report += ["", "MSFT supplies single-instrument and kernel inputs; the three aligned series supply the multi-instrument case.",
               "The input snapshot is frozen and SHA-256 verified. These are execution benchmarks, not strategy-return claims.",
              "The backtest workload measures GraphStrategy constructed with low-level symbolic nodes. Standalone native policies are compared against Python graphs in examples/compare_strategies.py and the Python tests.", "",
               "| Workload | Window | Instruments | Median ns/op | Min–max ns/op | Ops/s | C++ new calls/op |",
               "|---|---:|---:|---:|---:|---:|---:|"]
    for row in rows:
        report.append(f"| {row['workload']} | {row['window']} | {row['instruments']} | "
                      f"{float(row['median_ns_per_op']):.2f} | {float(row['min_ns_per_op']):.2f}–{float(row['max_ns_per_op']):.2f} | "
                      f"{float(row['ops_per_second']):,.0f} | {float(row['cpp_new_calls_per_op']):.4f} |")
    ordinary = [r for r in rows if r["workload"].endswith("ordinary") or r["workload"].startswith("graph")]
    if any(float(row["cpp_new_calls_per_op"]) != 0 for row in ordinary):
        raise ValueError("Ordinary kernel/graph evaluation unexpectedly allocated")
    report += ["", f"The ordinary samples contain {native['bars_per_series']:,} updates per independently prepared state and remain below the periodic rebuild interval.",
               "Forced-rebuild samples deliberately trigger a rebuild on every observation, exposing its O(window) cost separately.",
               "Allocation instrumentation counts C++ new/new[] and aligned new; it does not count C malloc/Eigen allocations.", "",
               f"CompiledNode: {native['sizeof_compiled_node']} bytes; Observation: {native['sizeof_observation']} bytes.",
               f"The example three-instrument nested plan has {native['example_plan_nodes']} nodes "
               f"({native['example_plan_node_storage_bytes']} bytes of node payload). Its per-runtime history payload is "
               f"{native['example_runtime_history_payload_bytes']} bytes, excluding vector/state metadata and result buffers.",
               f"Peak RSS for this entire benchmark process: {native['process_peak_rss_bytes']:,} bytes; this is not per-runtime memory.", "",
               "No concurrent scaling measurement or parallel batch infrastructure is included; TS-001.P.2 remains open.", ""]
    (args.output / "report.md").write_text("\n".join(report))
    print(args.output / "report.md")


if __name__ == "__main__":
    main()
