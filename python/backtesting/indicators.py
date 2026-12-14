"""Native indicators with stateless, batch and incremental APIs.

None represents a missing sample. SMA/RollingStd require a full valid window;
Lag may return an available historical sample even when the current one is None.
reset() clears observations and preserves configuration.
"""
from ._backtesting import Lag as Lag, RollingStd as RollingStd, SMA as SMA, EMA as EMA

__all__ = ["Lag", "RollingStd", "SMA", "EMA"]
