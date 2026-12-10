"""Drawdown display derived from the native equity curve."""
from __future__ import annotations

from typing import TYPE_CHECKING

from .._backtesting import BacktestResult
from ..types import DateArray, FloatArray
from . import _matplotlib
from ._data import drawdown_series, equity_series

if TYPE_CHECKING:
    from matplotlib.axes import Axes


def _draw(ax: Axes, dates: DateArray, values: FloatArray) -> Axes:
    ax.plot(dates, values, label="Drawdown", color="#dc2626", linewidth=1.2)
    ax.fill_between(dates, values, 0, color="#dc2626", alpha=0.12)
    ax.set(title="Drawdown", xlabel="Date", ylabel="Drawdown (%)")
    ax.set_ylim(bottom=0)
    ax.grid(alpha=0.2)
    _matplotlib.format_dates(ax)
    return ax


def drawdown(result: BacktestResult, *, ax: Axes | None = None) -> Axes:
    """Plot positive percentage drawdown; native result and metrics stay intact."""
    dates, values = equity_series(result)
    return _draw(_matplotlib.axes(ax), dates, drawdown_series(values))
