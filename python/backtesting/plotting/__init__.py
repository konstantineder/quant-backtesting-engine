"""Optional Matplotlib views of native BacktestResult values.

Importing this module does not import Matplotlib. Figures are created only
when a plot is requested; rendering and figure lifetime remain caller-owned.
"""
from .equity import equity as equity
from .drawdown import drawdown as drawdown
from .overview import overview as overview

__all__ = ["equity", "drawdown", "overview"]
