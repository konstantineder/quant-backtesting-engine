"""Base imports stay usable without the optional plotting dependency."""
import os
from pathlib import Path
import subprocess
import sys
from textwrap import dedent


def test_import_and_native_run_without_matplotlib():
    script = '''
import importlib.abc
import sys
class BlockMatplotlib(importlib.abc.MetaPathFinder):
    def find_spec(self, fullname, path=None, target=None):
        if fullname == "matplotlib" or fullname.startswith("matplotlib."):
            raise ModuleNotFoundError("blocked optional dependency", name="matplotlib")
sys.meta_path.insert(0, BlockMatplotlib())
import backtesting as bt
from backtesting import plotting
assert "matplotlib" not in sys.modules
assert bt.BacktestEngine is bt._backtesting.BacktestEngine
registry = bt.InstrumentRegistry(["MSFT"])
universe = bt.InstrumentUniverse(["MSFT"], registry)
graph = bt.GraphBuilder()
graph.set_output({"MSFT": graph.constant(0.0)})
data = bt.HistoricalMarketData(["2024-01-01"], ["MSFT"], [100.], [100.], [100.], [100.], [1.])
strategy = graph.compile(universe)
assert isinstance(strategy, bt.GraphStrategy)
result = bt.BacktestEngine().run(strategy, universe, data)
assert result.final_valuation.equity == 100000
try:
    plotting.equity(result)
except ImportError as error:
    assert "[plot]" in str(error)
else:
    raise AssertionError("Expected an actionable optional-dependency error")
'''
    completed = subprocess.run([sys.executable, "-c", script], capture_output=True, text=True)
    assert completed.returncode == 0, completed.stderr


def test_public_typing_examples_and_python_layer():
    import pytest
    pytest.importorskip("mypy")
    pytest.importorskip("matplotlib")
    root = Path(__file__).resolve().parents[2]
    completed = subprocess.run([sys.executable, "-m", "mypy", "--config-file", str(root / "pyproject.toml")],
                               cwd=root, capture_output=True, text=True)
    assert completed.returncode == 0, completed.stdout + completed.stderr


def test_native_stubs_match_public_runtime_api():
    import pytest
    pytest.importorskip("mypy")
    root = Path(__file__).resolve().parents[2]
    completed = subprocess.run([
        sys.executable, "-m", "mypy.stubtest", "backtesting._backtesting",
        "--allowlist", str(root / "test/python/typing/pybind-allowlist.txt"),
    ], cwd=root, capture_output=True, text=True)
    assert completed.returncode == 0, completed.stdout + completed.stderr


def test_type_checker_rejects_invalid_plot_and_engine_arguments(tmp_path):
    import pytest
    pytest.importorskip("mypy")
    pytest.importorskip("matplotlib")
    root = Path(__file__).resolve().parents[2]
    consumer = tmp_path / "invalid_consumer.py"
    consumer.write_text(dedent('''
    import backtesting as bt
    from backtesting import plotting

    def invalid(result: bt.BacktestResult, engine: bt.BacktestEngine,
                strategy: bt.GraphStrategy, universe: bt.InstrumentUniverse,
                data: bt.HistoricalMarketData) -> None:
        plotting.equity(result, ax="not an Axes")
        engine.run(strategy, universe, data, commission_bps=1.0)
        engine.run(InvalidCallback(), universe, data)

    class InvalidCallback:
        def on_bar(self, context: bt.StrategyContext) -> list[float]:
            return [1.0]

    '''))
    env = dict(os.environ, MYPYPATH=str(root / "python"))
    completed = subprocess.run([sys.executable, "-m", "mypy", "--strict", str(consumer)],
                               cwd=root, env=env, capture_output=True, text=True)
    assert completed.returncode == 1, completed.stdout + completed.stderr
    assert "[arg-type]" in completed.stdout
    assert "[call-arg]" in completed.stdout
