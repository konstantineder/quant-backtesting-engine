"""Independent Python callbacks equivalent to the native mean/SMA policies.

Pass a fresh instance directly to BacktestEngine.run.
Only signal calculation runs in Python; execution and results remain native.
"""
import math

import numpy as np
import backtesting as bt


class PythonMeanReversionStrategy(bt.StrategyCallback):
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


class PythonSmaCrossoverStrategy(bt.StrategyCallback):
    def __init__(self, instrument_index: int = 0, short_window: int = 5, long_window: int = 20):
        if not 0 < short_window < long_window:
            raise ValueError("Requires 0 < short_window < long_window")
        self.instrument_index = instrument_index
        self.sma_short = bt.indicators.SMA(short_window)
        self.sma_long = bt.indicators.SMA(long_window)
        self._last_bar_index: int | None = None

    def short_window(self) -> int:
        return self.sma_short.window

    def long_window(self) -> int:
        return self.sma_long.window

    def on_bar(self, context: bt.StrategyContext) -> bt.TargetWeights | None:
        if not 0 <= self.instrument_index < context.num_instruments:
            raise IndexError("instrument_index out of range for market data")
        expected_bar = 0 if self._last_bar_index is None else self._last_bar_index + 1
        if context.bar_index != expected_bar:
            raise ValueError("Stateful SMA requires consecutive bars starting at zero; use a fresh instance")
        # Feed one current observation to each indicator, including warmup bars.
        price = context.close(self.instrument_index)
        short = self.sma_short.update(price)
        long = self.sma_long.update(price)
        self._last_bar_index = context.bar_index
        if short is None or long is None:
            return None
        invested = short > long
        held = context.position_quantity(self.instrument_index)
        pending = context.pending_quantity(self.instrument_index)
        if invested and held >= 0.0 and pending >= 0.0 and (held > 0.0 or pending > 0.0):
            return None
        if not invested and held == 0.0 and pending == 0.0:
            return None
        weights = [0.0] * context.num_instruments
        weights[self.instrument_index] = 1.0 if invested else 0.0
        return bt.TargetWeights(weights)


class PythonMeanReversionPairtradingStrategy(bt.StrategyCallback):
    """Rolling OLS signals with fixed entry quantities until mean-reversion exit.

    Fit on the preceding window, excluding the signal bar. Size is one unit of
    the first instrument hedged by beta units of the second, not cash sizing.
    Positions and pending orders come from the engine's settled account state.
    """

    def __init__(self, instrument_index1: int = 0, instrument_index2: int = 1, window: int = 20,
                 entry: float = 2.0, exit: float = 0.5):
        if window < 3 or not (math.isfinite(entry) and math.isfinite(exit) and entry > exit >= 0):
            raise ValueError("Requires window >= 3 and finite entry > exit >= 0")
        if instrument_index1 == instrument_index2:
            raise ValueError("Pair requires two different instruments")
        self.instrument_index1 = instrument_index1
        self.instrument_index2 = instrument_index2
        self.window = window
        self.entry = entry
        self.exit = exit

    def on_bar(self, context: bt.StrategyContext) -> bt.TargetQuantities | None:
        if not (0 <= self.instrument_index1 < context.num_instruments and
                0 <= self.instrument_index2 < context.num_instruments):
            raise IndexError("instrument_index out of range for market data")
        if context.bar_index < self.window:
            return None
        prices1 = context.close_history(self.instrument_index1, self.window, lookback=1)
        prices2 = context.close_history(self.instrument_index2, self.window, lookback=1)
        # NumPy's linear algebra uses float64 here, including on platforms
        # where longdouble is wider and unsupported by linalg.lstsq.
        X = np.column_stack((prices2, np.ones(self.window)))
        coefficients, _, rank, _ = np.linalg.lstsq(X, prices1, rcond=None)
        if rank < 2:
            return None
        hedge_ratio, intercept = map(float, coefficients)
        if not (math.isfinite(hedge_ratio) and math.isfinite(intercept)):
            raise OverflowError("Non-finite pair-regression coefficient")
        fitted = hedge_ratio * prices2 + intercept
        spread = prices1 - fitted
        mean_spread = float(spread.mean())
        deviation_spread = float(np.sqrt(np.mean((spread - mean_spread) ** 2)))
        if not math.isfinite(mean_spread) or not math.isfinite(deviation_spread):
            raise OverflowError("Non-finite mean-reversion statistic")
        # Perfect fits can leave floating-point residuals. Treat variation at
        # price-roundoff scale as unavailable rather than generating huge z's.
        tolerance = 32 * np.finfo(np.float64).eps * max(float(np.max(np.abs(prices1))),
                                                      float(np.max(np.abs(fitted))))
        if deviation_spread <= tolerance:
            return None
        current_spread = (context.close(self.instrument_index1)
                          - hedge_ratio * context.close(self.instrument_index2) - intercept)
        z = (current_spread - mean_spread) / deviation_spread
        if not math.isfinite(z):
            raise OverflowError("Non-finite mean-reversion z-score")
        active = (context.in_position(self.instrument_index1) or context.in_position(self.instrument_index2)
                  or context.pending_quantity(self.instrument_index1) != 0.0
                  or context.pending_quantity(self.instrument_index2) != 0.0)
        if active:
            if abs(z) > self.exit:
                return None  # Keep the original quantities, even if beta changes.
            target1, target2 = 0.0, 0.0
        elif z < -self.entry:
            target1, target2 = 1.0, -hedge_ratio
        elif z > self.entry:
            target1, target2 = -1.0, hedge_ratio
        else:
            return None
        quantities = [0.0] * context.num_instruments
        quantities[self.instrument_index1] = target1
        quantities[self.instrument_index2] = target2
        return bt.TargetQuantities(quantities)
