"""Read stored native data; no accounting or execution is performed here."""
from __future__ import annotations

import math
import numpy as np

from .._backtesting import BacktestResult, HistoricalMarketData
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


def validate_benchmark(result: BacktestResult, benchmark: BacktestResult) -> None:
    if result.dates != benchmark.dates:
        raise ValueError("Strategy and benchmark dates must match")
    if not math.isclose(result.bars_per_year, benchmark.bars_per_year):
        raise ValueError("Strategy and benchmark annualization frequencies must match")
    if not result.equity_curve or not math.isclose(result.equity_curve[0], benchmark.equity_curve[0], rel_tol=1e-12):
        raise ValueError("Strategy and benchmark initial equity must match")


def price_series(result: BacktestResult, data: HistoricalMarketData,
                 instrument: int | str) -> tuple[DateArray, FloatArray, int, str]:
    if not result.instruments or result.instruments != data.instruments or result.dates != data.dates:
        raise ValueError("Price data must match the result's dates and instrument order")
    ids = data.instruments
    if isinstance(instrument, str):
        if instrument not in ids:
            raise ValueError(f"Unknown instrument: {instrument}")
        slot = ids.index(instrument)
    else:
        slot = instrument
    if not 0 <= slot < len(ids):
        raise ValueError("Instrument index out of range")
    dates: DateArray = np.asarray(result.dates, dtype="datetime64[D]")
    return dates, data.ohlcv(slot), slot, ids[slot]
