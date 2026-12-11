"""OHLC bars and emitted targets at decision times, separately from fills."""
from __future__ import annotations

from typing import TYPE_CHECKING
import numpy as np

from .._backtesting import BacktestResult, HistoricalMarketData
from ..types import DateArray, FloatArray
from . import _matplotlib
from ._data import price_series

if TYPE_CHECKING:
    from matplotlib.axes import Axes


def _draw(ax: Axes, dates: DateArray, bars: FloatArray, result: BacktestResult,
          slot: int, name: str, show_signals: bool) -> Axes:
    from matplotlib.collections import LineCollection
    from matplotlib.dates import date2num

    x = date2num(dates)  # type: ignore[no-untyped-call]
    width = float(np.min(np.diff(x))) * .22 if len(x) > 1 else .22
    opening, high, low, close = (bars[:, i] for i in range(4))
    wicks = np.stack((np.column_stack((x, low)), np.column_stack((x, high))), axis=1)
    opens = np.stack((np.column_stack((x - width, opening)), np.column_stack((x, opening))), axis=1)
    closes = np.stack((np.column_stack((x, close)), np.column_stack((x + width, close))), axis=1)
    colors = np.where(close >= opening, "#059669", "#dc2626")
    ax.add_collection(LineCollection(np.concatenate((wicks, opens, closes)).tolist(),
                                     colors=np.tile(colors, 3).tolist(), linewidths=.9))
    if show_signals:
        signals = result.signals
        for label, marker, color, direction in (
            ("Long target", "^", "#2563eb", 1),
            ("Short target", "v", "#d97706", -1),
        ):
            indices = [signal.bar_index for signal in signals
                       if int(np.sign(signal.targets[slot])) == direction]
            if indices:
                ax.scatter(x[indices], close[indices], label=label, marker=marker,
                           color=color, s=40, zorder=3)
        if ax.get_legend_handles_labels()[0]:
            ax.legend(loc="best", fontsize=8)
    ax.autoscale_view()
    ax.xaxis_date()
    ax.set(title=f"{name} — OHLC and target signals" if show_signals else f"{name} — OHLC",
           xlabel="Date", ylabel="Price")
    ax.grid(alpha=.2)
    _matplotlib.format_dates(ax)
    return ax


def prices(result: BacktestResult, data: HistoricalMarketData, *, instrument: int | str = 0,
           show_signals: bool = True, ax: Axes | None = None) -> Axes:
    """Draw one instrument; mark nonzero targets at bar close, hiding flat targets.

    A target is a desired holding, not an executed buy/sell. Rejected orders and
    targets that create no orders still retain their decision-time markers.
    """
    dates, bars, slot, name = price_series(result, data, instrument)
    if show_signals and not result.signals_recorded:
        raise ValueError("Signal history was not recorded; rerun with record_signals=True or hide signals")
    return _draw(_matplotlib.axes(ax), dates, bars, result, slot, name, show_signals)
