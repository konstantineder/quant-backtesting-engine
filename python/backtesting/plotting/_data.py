"""Read stored native data; no accounting or execution is performed here."""
from __future__ import annotations

import numpy as np

from .._backtesting import BacktestResult
from ..types import DateArray, FloatArray


def equity_series(result: BacktestResult) -> tuple[DateArray, FloatArray]:
    dates: DateArray = np.asarray(result.dates, dtype="datetime64[D]")
    values: FloatArray = np.asarray(result.equity_curve, dtype=np.float64)
    if values.size == 0:
        raise ValueError("An equity plot requires at least one observation")
    return dates, values


def drawdown_series(equity: FloatArray) -> FloatArray:
    """Positive percentage decline from the running peak, for display only.

    The native scalar PerformanceMetrics.max_drawdown remains authoritative.
    Native BacktestResult guarantees finite, strictly positive equity values.
    """
    peaks = np.maximum.accumulate(equity)
    values: FloatArray = 100.0 * (1.0 - equity / peaks)
    return values
