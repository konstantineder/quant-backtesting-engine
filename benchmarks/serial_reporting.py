"""Environment, measurements and profile artifacts for the serial baseline."""
import csv
import hashlib
import json
import os
from pathlib import Path
import platform
import resource
import statistics
import subprocess
import sys

from backtesting import _backtesting


def build_environment():
    extension = Path(_backtesting.__file__).resolve()
    build = extension.parents[2]
    cache = build / "CMakeCache.txt"
    settings = {}
    if cache.exists():
        for line in cache.read_text().splitlines():
            if line and not line.startswith(("#", "//")) and "=" in line:
                key, value = line.split("=", 1)
                settings[key.split(":", 1)[0]] = value
    compiler = settings.get("CMAKE_CXX_COMPILER")
    compiler_version = None
    if compiler:
        compiler_version = subprocess.check_output([compiler, "--version"], text=True).splitlines()[0]
    kind = settings.get("CMAKE_BUILD_TYPE", "unknown")
    root = Path(__file__).resolve().parents[1]
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
    dirty = bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=root, text=True).strip())
    source_hashes = {str(path.relative_to(root)): hashlib.sha256(path.read_bytes()).hexdigest()
                     for directory in (root / "benchmarks", root / "examples", root / "python")
                     for path in directory.rglob("*.py")}
    commands = []
    compilation_database = build / "compile_commands.json"
    if compilation_database.exists():
        commands = [entry for entry in json.loads(compilation_database.read_text())
                    if Path(entry["file"]).name in ("graph_strategy.cpp", "engine.cpp")]

    def read_optional(path):
        file = Path(path)
        return file.read_text().strip() if file.exists() else None
    cpu_model = platform.processor()
    if sys.platform == "linux":
        cpu_model = next((line.split(":", 1)[1].strip() for line in Path("/proc/cpuinfo").read_text().splitlines()
                          if line.startswith(("model name", "Hardware", "Processor"))), cpu_model)
    elif sys.platform == "darwin":
        cpu_model = subprocess.check_output(["sysctl", "-n", "machdep.cpu.brand_string"], text=True).strip()
    return {"system": platform.platform(), "machine": platform.machine(), "cpu_model": cpu_model or "not exposed by OS/container",
            "logical_cpus": os.cpu_count(),
            "memory_total": (read_optional("/proc/meminfo") or "").splitlines()[:1],
            "arm_cpu_identity": [line.strip() for line in (read_optional("/proc/cpuinfo") or "").split("\n\n")[0].splitlines()
                                 if line.startswith(("CPU implementer", "CPU architecture", "CPU part", "CPU variant", "CPU revision"))],
            "cpu_affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
            "git_revision": revision, "git_dirty": dirty, "python_source_sha256": source_hashes,
            "representative_compile_commands": commands, "python": sys.version, "python_executable": sys.executable,
            "extension": str(extension), "extension_sha256": hashlib.sha256(extension.read_bytes()).hexdigest(),
            "cmake_build_directory": str(build), "build_type": kind, "compiler": compiler_version,
            "cxx_flags": settings.get("CMAKE_CXX_FLAGS", ""),
            "configuration_flags": settings.get(f"CMAKE_CXX_FLAGS_{kind.upper()}", ""),
            "cpu_quota": read_optional("/sys/fs/cgroup/cpu.max"),
            "memory_limit": read_optional("/sys/fs/cgroup/memory.max"),
            "thread_environment": {key: os.environ.get(key) for key in
                                   ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS")}}


def memory_usage():
    # ru_maxrss is a lifetime high-water mark, never a per-object allocation count.
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    current = None
    if sys.platform == "linux":
        current = int(Path("/proc/self/statm").read_text().split()[1]) * os.sysconf("SC_PAGE_SIZE")
    return {"rss_bytes": current, "process_peak_rss_bytes": int(peak if sys.platform == "darwin" else peak * 1024)}


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n")


def write_csv(path, rows):
    if rows:
        with path.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)


def summarize(rows):
    groups = {}
    for row in rows:
        groups.setdefault((row["scenario"], row["backend"], row["phase"]), []).append(row)
    results = []
    for (scenario, backend, phase), samples in groups.items():
        per_run = [row["total_ns"] / row["repetitions"] for row in samples]
        median = statistics.median(per_run)
        results.append({"scenario": scenario, "backend": backend, "phase": phase,
                        "bars": samples[0]["bars"], "instruments": samples[0]["instruments"],
                        "total_measured_ns": sum(row["total_ns"] for row in samples),
                        "median_ns_per_backtest": median, "min_ns": min(per_run), "max_ns": max(per_run),
                        "median_ns_per_bar": median / samples[0]["bars"] if phase == "backtest" else None,
                        "operations_per_second": 1e9 / median})
    return results


def profile_reports(profiler, directory, name):
    import pstats
    directory.mkdir(parents=True, exist_ok=True)
    profiler.dump_stats(str(directory / f"{name}.prof"))
    for order in ("cumulative", "tottime", "calls"):
        with (directory / f"{name}-{order}.txt").open("w") as stream:
            pstats.Stats(profiler, stream=stream).strip_dirs().sort_stats(order).print_stats(40)
