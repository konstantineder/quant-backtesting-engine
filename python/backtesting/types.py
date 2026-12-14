"""Shared public aliases; native types remain the actual pybind classes."""
from typing import Protocol, TypeAlias

import numpy as np
from numpy.typing import NDArray

from ._backtesting import (
    CompiledStrategy, GraphStrategy, MeanReversionStrategy, SmaCrossoverStrategy, StatefulSmaCrossoverStrategy,
    StrategyContext, TargetWeights, TargetQuantities,
)

FloatArray: TypeAlias = NDArray[np.float64]
DateArray: TypeAlias = NDArray[np.datetime64]


class StrategyCallback(Protocol):
    """Structural interface accepted by BacktestEngine.run; inheritance is optional."""

    def on_bar(self, context: StrategyContext) -> TargetWeights | TargetQuantities | None: ...


Strategy: TypeAlias = CompiledStrategy | GraphStrategy | MeanReversionStrategy | SmaCrossoverStrategy | StatefulSmaCrossoverStrategy | StrategyCallback
