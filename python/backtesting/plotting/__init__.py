"""Optional Matplotlib views of native BacktestResult values.

Importing this module does not import Matplotlib. Figures are created only
when a plot is requested; rendering and figure lifetime remain caller-owned.
"""
from .equity import equity as equity
from .drawdown import drawdown as drawdown
from .overview import overview as overview
from .overview import PlotPanel as PlotPanel
from .prices import prices as prices
from .performance import performance as performance
from .benchmark import buy_and_hold as buy_and_hold

__all__ = ["equity", "drawdown", "overview", "prices", "performance", "buy_and_hold", "PlotPanel"]
