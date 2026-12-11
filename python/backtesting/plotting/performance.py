"""Performance table using the native result's stored metrics."""
from __future__ import annotations

from typing import TYPE_CHECKING

from .._backtesting import BacktestResult
from . import _matplotlib
from ._data import equity_series, validate_benchmark

if TYPE_CHECKING:
    from matplotlib.axes import Axes


def _values(result: BacktestResult) -> list[str]:
    metrics = result.metrics
    annual = metrics.annual_return
    return [f"{metrics.total_return:.2%}", "—" if annual is None else f"{annual:.2%}",
            f"{metrics.max_drawdown:.2%}", f"{metrics.volatility:.2%}", f"{metrics.sharpe_ratio:.2f}",
            f"{result.final_valuation.equity:,.2f}", f"{result.final_valuation.total_fees:,.2f}",
            str(len(result.fills)), str(result.num_rejections)]


def performance(result: BacktestResult, *, benchmark: BacktestResult | None = None,
                ax: Axes | None = None) -> Axes:
    """Render total/annual returns, drawdown, volatility, Sharpe, equity and fees.

    Annual return is geometric, based on the result's configured bars_per_year
    and n-1 observed return intervals. Unavailable values are shown as an em dash.
    """
    equity_series(result)
    columns = ["Strategy"]
    values = [_values(result)]
    if benchmark is not None:
        validate_benchmark(result, benchmark)
        columns.append("Buy & Hold")
        values.append(_values(benchmark))
    target = _matplotlib.axes(ax)
    from matplotlib.transforms import Bbox
    target.set_axis_off()
    target.set_title("Performance comparison")
    rows = ("Total return", "Annual return (CAGR)", "Max drawdown", "Annual volatility",
            "Sharpe (rf=0)", "Final equity", "Fees", "Fills", "Rejected orders")
    table = target.table(cellText=[list(row) for row in zip(*values)], rowLabels=rows,
                         colLabels=columns, cellLoc="right", loc="center", bbox=Bbox.from_bounds(.30, .05, .70, .85))
    table.auto_set_font_size(False)
    table.set_fontsize(9)
    for (row, column), cell in table.get_celld().items():
        if row == 0:
            cell.set_facecolor("#e2e8f0")
            cell.set_text_props(weight="bold")
        elif row % 2 == 0:
            cell.set_facecolor("#f1f5f9")
        cell.set_edgecolor("#cbd5e1")
    return target
