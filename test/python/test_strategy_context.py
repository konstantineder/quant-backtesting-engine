"""Portfolio observations are settled at this bar and retained as snapshots."""
import gc

import numpy as np
import pytest
import backtesting as bt
from python_strategies import PythonSmaCrossoverStrategy


def test_context_portfolio_values_follow_fills_and_retained_snapshots_do_not_change():
    close = np.array([[100., 200.], [110., 200.], [120., 200.], [115., 200.]])
    ids = ["AAPL", "MSFT"]
    data = bt.HistoricalMarketData([f"2024-01-0{i}" for i in range(1, 5)], ids,
                                   close, close, close, close, np.ones_like(close))
    universe = bt.InstrumentUniverse(ids, bt.InstrumentRegistry(ids))

    class Capture:
        def __init__(self):
            self.contexts = []

        def on_bar(self, context):
            self.contexts.append(context)
            for name in ("position_quantity", "average_entry_price", "pending_quantity", "in_position"):
                method = getattr(context, name)
                assert method(0) == method("AAPL")
                with pytest.raises(IndexError):
                    method(2)
                with pytest.raises(IndexError):
                    method("UNKNOWN")
            if context.bar_index == 0:
                return bt.TargetQuantities([2., -1.])
            if context.bar_index == 2:
                return bt.TargetQuantities([0., 0.])
            return None

    callback = Capture()
    result = bt.BacktestEngine(bt.BacktestConfig(initial_cash=1000.)).run(callback, universe, data)
    assert [fill.bar_index for fill in result.fills] == [1, 1, 3, 3]
    del data
    gc.collect()
    first, entry, held, flat = callback.contexts
    assert not first.in_position() and first.cash == first.equity == 1000.
    assert first.position_quantity(0) == first.average_entry_price(0) == 0.
    assert entry.in_position() and entry.in_position(0) and entry.in_position("MSFT")
    assert entry.position_quantity(0) == 2. and entry.position_quantity(1) == -1.
    assert entry.average_entry_price("AAPL") == 110. and entry.average_entry_price(1) == 200.
    assert entry.pending_quantity(0) == entry.pending_quantity(1) == 0.
    assert entry.cash == 980. and entry.equity == 1000.
    assert held.cash == 980. and held.equity == 1020.
    assert not flat.in_position() and flat.position_quantity(0) == flat.position_quantity(1) == 0.
    assert flat.cash == flat.equity == result.final_valuation.equity == 1010.
    assert flat.average_entry_price(0) == flat.average_entry_price(1) == 0.
    with pytest.raises(AttributeError):
        flat.cash = 0.


def test_python_sma_uses_positions_and_exits_when_signal_turns_flat():
    prices = np.array([100., 102., 104., 90., 89.])
    ids = ["AAPL"]
    data = bt.HistoricalMarketData([f"2024-01-0{i}" for i in range(1, 6)], ids,
                                   prices, prices, prices, prices, np.ones(5))
    universe = bt.InstrumentUniverse(ids, bt.InstrumentRegistry(ids))
    strategy = PythonSmaCrossoverStrategy(0, 1, 2)
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=1000.))
    result = engine.run(strategy, universe, data)
    assert [fill.bar_index for fill in result.fills] == [2, 4]
    assert result.fills[0].quantity > 0 and result.fills[1].quantity < 0
    assert result.final_valuation.position_market_value == 0.
    # The streaming indicators belong to this instance and cannot restart at bar zero.
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(strategy, universe, data)
    repeated = engine.run(PythonSmaCrossoverStrategy(0, 1, 2), universe, data)
    assert repeated.equity_curve == result.equity_curve


@pytest.mark.parametrize("strategy_type", [bt.SmaCrossoverStrategy, PythonSmaCrossoverStrategy])
def test_sma_retries_after_rejection_using_actual_account_state(strategy_type):
    close = np.array([100., 102., 104., 106.])
    opening = np.array([100., 102., 200., 50.])
    ids = ["AAPL"]
    data = bt.HistoricalMarketData([f"2024-01-0{i}" for i in range(1, 5)], ids,
        opening, np.maximum(opening, close), np.minimum(opening, close), close, np.ones(4))
    universe = bt.InstrumentUniverse(ids, bt.InstrumentRegistry(ids))
    engine = bt.BacktestEngine(bt.BacktestConfig(
        initial_cash=1000., trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY))
    result = engine.run(strategy_type(0, 1, 2), universe, data)
    assert len(result.rejections) == 1 and result.rejections[0].bar_index == 2
    assert len(result.fills) == 1 and result.fills[0].bar_index == 3
    assert result.fills[0].quantity == pytest.approx(1000. / 104.)
