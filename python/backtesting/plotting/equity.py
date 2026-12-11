"""Equity visualization based on the engine's stored equity curve."""
from __future__ import annotations

from typing import TYPE_CHECKING

from .._backtesting import BacktestResult
from ..types import DateArray, FloatArray
from . import _matplotlib
from ._data import equity_series, validate_benchmark

if TYPE_CHECKING:
    from matplotlib.axes import Axes


def _draw(ax: Axes, dates: DateArray, values: FloatArray, label: str, color: str = "#2563eb") -> Axes:
    ax.plot(dates, values, label=label, color=color, linewidth=1.5)
    ax.set(title="Equity", xlabel="Date", ylabel="Equity")
    ax.grid(alpha=0.2)
    _matplotlib.format_dates(ax)
    return ax


def equity(result: BacktestResult, *, benchmark: BacktestResult | None = None,
           ax: Axes | None = None, label: str = "Equity") -> Axes:
    """Plot stored equity and return an Axes; never calls show().

    Supply ax to embed the curve in an existing figure. The caller owns figures
    created by this function and may display, save or close them.
    """
    dates, values = equity_series(result)
    if benchmark is not None:
        validate_benchmark(result, benchmark)
    target = _draw(_matplotlib.axes(ax), dates, values, label)
    if benchmark is not None:
        benchmark_dates, benchmark_values = equity_series(benchmark)
        _draw(target, benchmark_dates, benchmark_values, "Buy & Hold", "#d97706")
        target.legend(loc="best")
    return target
