"""Exercise the shared benchmark workloads against the real native engine."""
import importlib
from pathlib import Path
import pstats
import sys

import pytest

ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture
def benchmark(monkeypatch):
    monkeypatch.syspath_prepend(str(ROOT / "benchmarks"))
    return importlib.import_module("serial_scenarios")


@pytest.mark.parametrize("strategy", ["mean", "sma"])
@pytest.mark.parametrize("instruments", [1, 3])
def test_shared_workloads_use_fresh_equivalent_policies(benchmark, strategy, instruments):
    data, metadata = benchmark.load_snapshot(ROOT / "examples/data", instruments, 40)
    workload = benchmark.Workload(benchmark.Scenario(strategy, 40, instruments), data)
    assert len(metadata) == instruments
    assert workload.validate()["rejections"] == 0
    for backend in ("native", "graph", "python"):
        first, second = workload.run(backend), workload.run(backend)
        benchmark.assert_results_equal(first, second)


def load_runner(monkeypatch):
    import importlib.util
    monkeypatch.syspath_prepend(str(ROOT / "benchmarks"))
    spec = importlib.util.spec_from_file_location("serial_benchmark_entry", ROOT / "benchmarks/compare_strategies.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def test_measurements_separate_compile_initialize_and_backtest(benchmark, monkeypatch):
    runner = load_runner(monkeypatch)
    data, _ = benchmark.load_snapshot(ROOT / "examples/data", 1, 40)
    workload = benchmark.Workload(benchmark.Scenario("sma", 40, 1), data)
    rows = runner.measure(workload, ["native", "graph", "python"], 2, 3, 1)
    assert len(rows) == 21
    assert {row["phase"] for row in rows if row["backend"] == "graph"} == {"initialize", "backtest", "build_compile"}
    assert all(row["total_ns"] > 0 and row["repetitions"] == 2 for row in rows)
    summary = runner.summarize(rows)
    assert len(summary) == 7
    assert all(row["median_ns_per_bar"] is None for row in summary if row["phase"] != "backtest")


def test_profile_failure_still_saves_readable_profile_and_reports(monkeypatch, tmp_path):
    runner = load_runner(monkeypatch)
    def fail():
        raise ValueError("candidate failure")
    with pytest.raises(ValueError, match="candidate failure"):
        runner.profile_action(fail, 1, tmp_path, "failed")
    assert pstats.Stats(str(tmp_path / "failed.prof")).total_calls > 0
    for order in ("calls", "tottime", "cumulative"):
        assert (tmp_path / f"failed-{order}.txt").stat().st_size > 0


def test_callback_probe_counts_all_real_engine_bars(benchmark, monkeypatch):
    runner = load_runner(monkeypatch)
    data, _ = benchmark.load_snapshot(ROOT / "examples/data", 3, 40)
    workload = benchmark.Workload(benchmark.Scenario("sma", 40, 3), data)
    probe = runner.CallbackProbe()
    strategy = probe.wrap(workload.construct_strategy("python"))
    actual = workload.engine.run(strategy, workload.universe, data, workload.execution)
    benchmark.assert_results_equal(actual, workload.run("native"))
    assert probe.calls == 40 and probe.total_ns > 0


def test_timing_rejects_non_release_extension_before_creating_output(monkeypatch, tmp_path):
    runner = load_runner(monkeypatch)
    monkeypatch.setattr(runner, "build_environment", lambda: {"build_type": "Debug"})
    output = tmp_path / "baseline"
    monkeypatch.setattr(sys, "argv", ["benchmark", "--output", str(output)])
    with pytest.raises(SystemExit) as caught:
        runner.main()
    assert caught.value.code == 2 and not output.exists()


def test_memory_records_retained_and_released_results(benchmark, monkeypatch):
    runner = load_runner(monkeypatch)
    result = runner.memory_worker(benchmark.Scenario("sma", 40, 1), "graph", ROOT / "examples/data")
    assert set(result["points"]) == {"imported", "data_loaded", "shared_setup", "policy_initialized", "result_retained", "result_released"}
    assert result["points"]["result_retained"]["process_peak_rss_bytes"] > 0
    assert result["final_equity"] > 0
