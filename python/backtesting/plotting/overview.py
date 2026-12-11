"""Selectable OHLC/signals, equity, drawdown and performance panels."""
from __future__ import annotations

from typing import TYPE_CHECKING, Literal
from collections.abc import Sequence

from .._backtesting import BacktestResult, HistoricalMarketData
from ._data import drawdown_series, equity_series, price_series, validate_benchmark
from ._matplotlib import subplots
from .drawdown import _draw as _draw_drawdown
from .equity import _draw as _draw_equity
from .prices import _draw as _draw_prices
from .performance import performance

if TYPE_CHECKING:
    from matplotlib.figure import Figure


PlotPanel = Literal["prices", "equity", "drawdown", "performance"]


def overview(result: BacktestResult, *, data: HistoricalMarketData | None = None,
             benchmark: BacktestResult | None = None,
             panels: Sequence[PlotPanel] = ("equity", "drawdown"),
             instruments: Sequence[str] | None = None, show_signals: bool = True,
             show_benchmark: bool = False,
             figsize: tuple[float, float] | None = None, title: str = "Backtest overview") -> Figure:
    """Compose selected panels in order; prices expands to one row per instrument.

    Existing calls retain the two-panel equity/drawdown view. Price panels need
    original, aligned market data; buy-and-hold is a separately executed result.
    """
    selected = list(panels)
    if not selected or len(set(selected)) != len(selected) or set(selected) - {"prices", "equity", "drawdown", "performance"}:
        raise ValueError("Select distinct panels from prices, equity, drawdown, performance")
    dates, values = equity_series(result)
    if benchmark is not None:
        validate_benchmark(result, benchmark)
    series = []
    if "prices" in selected:
        if data is None:
            raise ValueError("Price panels require market data")
        names = list(instruments) if instruments is not None else data.instruments
        if not names or len(set(names)) != len(names):
            raise ValueError("Select at least one instrument without duplicates")
        if show_signals and not result.signals_recorded:
            raise ValueError("Signal history was not recorded; rerun with record_signals=True or hide signals")
        series = [price_series(result, data, name) for name in names]
    rows = len(selected) + (len(series) - 1 if "prices" in selected else 0)
    figure, axes = subplots(rows, figsize or (11., 3.2 * rows))
    offset = 0
    time_axes = []
    for panel in selected:
        if panel == "prices":
            for price_dates, bars, slot, name in series:
                _draw_prices(axes[offset], price_dates, bars, result, slot, name, show_signals)
                time_axes.append(axes[offset])
                offset += 1
            continue
        ax = axes[offset]
        if panel == "equity":
            time_axes.append(ax)
            _draw_equity(ax, dates, values, "Strategy")
            if benchmark is not None and show_benchmark:
                benchmark_dates, benchmark_values = equity_series(benchmark)
                _draw_equity(ax, benchmark_dates, benchmark_values, "Buy & Hold", "#d97706")
                ax.legend(loc="best")
        elif panel == "drawdown":
            time_axes.append(ax)
            _draw_drawdown(ax, dates, drawdown_series(values))
        else:
            performance(result, benchmark=benchmark, ax=ax)
        offset += 1
    # A trailing table has no x-axis. Shared axes would otherwise hide every
    # date label, so show them on the last actual time-series panel instead.
    for ax in time_axes:
        last = ax is time_axes[-1]
        ax.tick_params(axis="x", labelbottom=last)
        ax.set_xlabel("Date" if last else "")
    figure.suptitle(title)
    return figure
