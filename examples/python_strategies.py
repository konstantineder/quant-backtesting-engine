"""Independent Python callbacks equivalent to the native mean/SMA policies.

Pass a fresh instance directly to BacktestEngine.run.
Only signal calculation runs in Python; execution and results remain native.
"""
import math

import numpy as np
import backtesting as bt


class PythonMeanReversionStrategy:
    def __init__(self, instrument_index: int = 0, window: int = 20,
                 entry: float = 2.0, exit: float = 0.5):
        if window < 2 or not (math.isfinite(entry) and math.isfinite(exit) and entry > exit >= 0):
            raise ValueError("Requires window >= 2 and finite entry > exit >= 0")
        self.instrument_index = instrument_index
        self.window = window
        self.entry = entry
        self.exit = exit
        self.previous_target: float | None = None

    def on_bar(self, context: bt.StrategyContext) -> bt.TargetWeights | None:
        if not 0 <= self.instrument_index < context.num_instruments:
            raise IndexError("instrument_index out of range for market data")
        if context.bar_index < self.window - 1:
            return None
        prices = context.close_history(self.instrument_index, self.window).astype(np.longdouble)
        # Independent batch statistics; center first, as in the native reference,
        # to retain small variations when absolute price levels are large.
        offsets = prices - prices[0]
        mean_offset = offsets.mean()
        mean = float(prices[0] + mean_offset)
        deviation = float(np.sqrt(np.mean((offsets - mean_offset) ** 2)))
        if not math.isfinite(mean) or not math.isfinite(deviation):
            raise OverflowError("Non-finite mean-reversion statistic")
        if deviation == 0:
            return None
        z = (float(prices[-1]) - mean) / deviation
        if not math.isfinite(z):
            raise OverflowError("Non-finite mean-reversion z-score")
        if z < -self.entry:
            target = 1.0
        elif z > self.entry:
            target = -1.0
        elif -self.exit <= z <= self.exit:
            target = 0.0
        else:
            return None
        if target == self.previous_target:
            return None
        self.previous_target = target
        weights = [0.0] * context.num_instruments
        weights[self.instrument_index] = target
        return bt.TargetWeights(weights)


class PythonSmaCrossoverStrategy:
    def __init__(self, instrument_index: int = 0, short_window: int = 5, long_window: int = 20):
        if not 0 < short_window < long_window:
            raise ValueError("Requires 0 < short_window < long_window")
        self.instrument_index = instrument_index
        self.short_window = short_window
        self.long_window = long_window
        self.previous_signal: bool | None = None

    def on_bar(self, context: bt.StrategyContext) -> bt.TargetWeights | None:
        if not 0 <= self.instrument_index < context.num_instruments:
            raise IndexError("instrument_index out of range for market data")
        if context.bar_index < self.long_window - 1:
            return None
        prices = context.close_history(self.instrument_index, self.long_window)
        # Match the native policy's newest-to-oldest double accumulation order.
        short = sum(float(price) for price in prices[-self.short_window:][::-1]) / self.short_window
        long = sum(float(price) for price in prices[::-1]) / self.long_window
        invested = short > long
        if invested == self.previous_signal:
            return None
        self.previous_signal = invested
        weights = [0.0] * context.num_instruments
        weights[self.instrument_index] = 1.0 if invested else 0.0
        return bt.TargetWeights(weights)
