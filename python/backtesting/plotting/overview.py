"""Combined equity and drawdown view."""
from __future__ import annotations

from typing import TYPE_CHECKING

from .._backtesting import BacktestResult
from ._data import drawdown_series, equity_series
from ._matplotlib import subplots
from .drawdown import _draw as _draw_drawdown
from .equity import _draw as _draw_equity

if TYPE_CHECKING:
    from matplotlib.figure import Figure


def overview(result: BacktestResult, *, figsize: tuple[float, float] = (10.0, 6.0),
             title: str = "Backtest overview") -> Figure:
    """Create a two-panel Figure from one extraction of native curve data."""
    dates, values = equity_series(result)
    figure, panels = subplots(2, figsize)
    _draw_equity(panels[0], dates, values, "Equity")
    panels[0].set_xlabel("")
    _draw_drawdown(panels[1], dates, drawdown_series(values))
    figure.suptitle(title)
    return figure
