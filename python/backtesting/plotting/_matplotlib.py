"""Import the optional backend only when a plot is actually requested."""
from __future__ import annotations

from typing import TYPE_CHECKING, cast

if TYPE_CHECKING:
    from matplotlib.axes import Axes
    from matplotlib.figure import Figure


def subplots(rows: int, figsize: tuple[float, float]) -> tuple[Figure, list[Axes]]:
    try:
        from matplotlib import pyplot
    except ModuleNotFoundError as error:
        if error.name == "matplotlib":
            raise ImportError(
                "Plotting requires Matplotlib; install quant-backtesting-engine[plot] "
                "or run pip install '.[plot]' from the repository."
            ) from error
        raise
    figure, grid = pyplot.subplots(rows, 1, squeeze=False, sharex=True, figsize=figsize,
                                   layout="constrained")
    return figure, [cast("Axes", grid[index, 0]) for index in range(rows)]


def axes(ax: Axes | None) -> Axes:
    if ax is not None:
        return ax
    _, created = subplots(1, (10.0, 3.5))
    return created[0]


def format_dates(ax: Axes) -> None:
    from matplotlib.dates import AutoDateLocator, ConciseDateFormatter
    locator = AutoDateLocator()  # type: ignore[no-untyped-call]
    ax.xaxis.set_major_locator(locator)
    ax.xaxis.set_major_formatter(ConciseDateFormatter(locator))  # type: ignore[no-untyped-call]
