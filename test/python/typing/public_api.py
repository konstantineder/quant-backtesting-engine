"""Statically checked examples of the public, typed package surface."""
from matplotlib.axes import Axes
from matplotlib.figure import Figure
from typing_extensions import assert_type

import backtesting as bt
from backtesting import plotting
from backtesting.types import Strategy


def run_and_plot(data: bt.HistoricalMarketData, compiled: bt.CompiledStrategy) -> Figure:
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100_000.0))
    policy: Strategy = bt.GraphStrategy(compiled)
    result = engine.run(policy, universe, data, bt.ExecutionModel(commission_bps=1.0))
    assert_type(result, bt.BacktestResult)
    assert_type(result.equity_curve, list[float])
    assert_type(result.risk_history, list[bt.PortfolioRisk])
    assert_type(result.final_valuation.cash, float)
    assert_type(plotting.equity(result), Axes)
    assert_type(plotting.drawdown(result), Axes)
    return plotting.overview(result)


def build_expression(graph: bt.GraphBuilder) -> bt.Expression:
    price = graph.close("MSFT")
    assert_type(price.sma(20), bt.Expression)
    assert_type(bt.where(price > price.sma(20), 1.0, 0.0), bt.Expression)
    return price.returns()


class QuantityCallback:
    def on_bar(self, context: bt.StrategyContext) -> bt.TargetQuantities | None:
        assert_type(context.close_history("MSFT", 1), bt.types.FloatArray)
        assert_type(context.bar(0), bt.Bar)
        if context.bar_index == 0:
            return bt.TargetQuantities([2.0])
        return None


def run_callback(data: bt.HistoricalMarketData, universe: bt.InstrumentUniverse) -> bt.BacktestResult:
    callback: bt.StrategyCallback = QuantityCallback()
    strategy: Strategy = callback
    return bt.BacktestEngine().run(strategy, universe, data)


def run_compiled(data: bt.HistoricalMarketData, universe: bt.InstrumentUniverse,
                 compiled: bt.CompiledStrategy) -> bt.BacktestResult:
    strategy: Strategy = compiled
    result = bt.BacktestEngine().run(strategy, universe, data)
    assert_type(result, bt.BacktestResult)
    return result
