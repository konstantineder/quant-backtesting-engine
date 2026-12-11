"""Buy-and-hold targets executed by the existing native backtest engine."""
from __future__ import annotations

import math
from collections.abc import Mapping

from .._backtesting import (
    BacktestConfig, BacktestEngine, BacktestResult, ExecutionModel,
    HistoricalMarketData, InstrumentRegistry, InstrumentUniverse, StrategyContext, TargetWeights,
)


def buy_and_hold(data: HistoricalMarketData, *, config: BacktestConfig | None = None,
                 execution_model: ExecutionModel | None = None,
                 weights: Mapping[str, float] | None = None) -> BacktestResult:
    """Enter at the next open after bar zero; hold without rebalancing.

    Defaults to equal weights across all instruments. Pass the strategy engine's
    config and execution model to compare identical capital, costs and financing.
    Quantities follow normal engine semantics, including possible rejections.
    """
    ids = data.instruments
    if weights is None:
        targets = [1. / len(ids)] * len(ids)
    else:
        if set(weights) - set(ids):
            raise ValueError("Benchmark weights contain unknown instruments")
        targets = [float(weights.get(name, 0.)) for name in ids]
        if any(not math.isfinite(value) or value < 0 for value in targets):
            raise ValueError("Buy-and-hold weights must be finite and nonnegative")
        if not math.isclose(sum(targets), 1., rel_tol=1e-12, abs_tol=1e-12):
            raise ValueError("Buy-and-hold weights must sum to one")

    class BuyAndHold:
        def on_bar(self, context: StrategyContext) -> TargetWeights | None:
            return TargetWeights(targets) if context.bar_index == 0 else None

    registry = InstrumentRegistry(ids)
    universe = InstrumentUniverse(ids, registry)
    engine = BacktestEngine(config or BacktestConfig())
    return engine.run(BuyAndHold(), universe, data, execution_model or ExecutionModel())
