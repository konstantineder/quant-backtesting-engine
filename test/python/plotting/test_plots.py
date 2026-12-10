"""Check plot data, caller-owned axes, exports and native result preservation."""
import io
import os
import tempfile

os.environ.setdefault("MPLCONFIGDIR", tempfile.mkdtemp(prefix="qbe-mpl-"))

import numpy as np
import pytest
matplotlib = pytest.importorskip("matplotlib")
matplotlib.use("Agg")
from matplotlib import pyplot as plt
from matplotlib.axes import Axes
from matplotlib.figure import Figure

import backtesting as bt
from backtesting import plotting


@pytest.fixture
def result():
    prices = np.array([100., 120., 90., 110.])
    data = bt.HistoricalMarketData(["2024-01-01", "2024-01-02", "2024-01-03", "2024-01-04"],
                                   ["MSFT"], prices, prices, prices, prices, np.ones(4))
    registry = bt.InstrumentRegistry(["MSFT"])
    universe = bt.InstrumentUniverse(["MSFT"], registry)
    graph = bt.GraphBuilder()
    graph.set_output({"MSFT": graph.constant(1)}, target_kind=bt.TargetKind.QUANTITIES)
    return bt.BacktestEngine(bt.BacktestConfig(initial_cash=1000)).run(
        bt.GraphStrategy(graph.compile(universe)), universe, data)


@pytest.fixture(autouse=True)
def close_figures():
    yield
    plt.close("all")


def test_equity_uses_native_values_and_reuses_supplied_axes(result):
    figure, ax = plt.subplots()
    existing_figures = plt.get_fignums()
    plotted = plotting.equity(result, ax=ax, label="Native equity")
    assert plotted is ax and plotted.figure is figure
    assert plt.get_fignums() == existing_figures
    np.testing.assert_array_equal(ax.lines[0].get_ydata(), [1000., 1000., 970., 990.])
    np.testing.assert_array_equal(ax.lines[0].get_xdata(), np.array(result.dates, dtype="datetime64[D]"))
    assert ax.lines[0].get_label() == "Native equity"
    assert result.equity_curve == [1000., 1000., 970., 990.]
    assert isinstance(result, bt.BacktestResult)
    assert bt.BacktestResult is bt._backtesting.BacktestResult
    assert not hasattr(result, "position_history")


def test_drawdown_matches_known_path_and_native_maximum(result):
    ax = plotting.drawdown(result)
    assert isinstance(ax, Axes)
    np.testing.assert_allclose(ax.lines[0].get_ydata(), [0., 0., 3., 1.])
    assert max(ax.lines[0].get_ydata()) / 100 == pytest.approx(result.metrics.max_drawdown)
    assert ax.get_ylabel() == "Drawdown (%)"


def test_overview_returns_exportable_figure_without_show(result, monkeypatch):
    def unexpected_show(*args, **kwargs):
        pytest.fail("Plotting must leave display decisions to the caller")
    monkeypatch.setattr(plt, "show", unexpected_show)
    figure = plotting.overview(result, figsize=(8., 5.), title="Native result")
    assert isinstance(figure, Figure)
    assert len(figure.axes) == 2
    np.testing.assert_array_equal(figure.axes[0].lines[0].get_ydata(), result.equity_curve)
    np.testing.assert_allclose(figure.axes[1].lines[0].get_ydata(), [0., 0., 3., 1.])
    png, svg = io.BytesIO(), io.BytesIO()
    figure.savefig(png, format="png")
    figure.savefig(svg, format="svg")
    assert png.getvalue().startswith(b"\x89PNG")
    assert b"<svg" in svg.getvalue()
