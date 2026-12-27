import gc
import numpy as np
import pytest
import backtesting as bt
from backtesting.optimization import TrainTestConfig


@pytest.fixture
def data():
    prices = np.arange(16, dtype=float).reshape(8, 2) + 100.
    return bt.HistoricalMarketData([f'2024-01-{i:02}' for i in range(1, 9)], ['MSFT', 'AAPL'],
        prices, prices+5, prices-5, prices+1, prices*10)


@pytest.mark.parametrize('start,stop', [(0, 3), (3, 8), (1, 7), (0, 8), (7, 8)])
def test_exact_owning_slice(data, start, stop):
    original_dates = data.dates
    expected = [data.ohlcv(i)[start:stop].copy() for i in range(2)]
    sliced = data.slice(start, stop)
    assert sliced.num_bars == stop-start
    assert sliced.dates == original_dates[start:stop]
    assert sliced.instruments == ['MSFT', 'AAPL']
    for i, instrument in enumerate(sliced.instruments):
        np.testing.assert_array_equal(sliced.ohlcv(instrument), expected[i])
    assert data.dates == original_dates
    del data
    gc.collect()
    np.testing.assert_array_equal(sliced.ohlcv(1), expected[1])


@pytest.mark.parametrize('start,stop,error', [
    (0, 0, ValueError), (3, 2, ValueError), (0, 9, IndexError),
    (-1, 4, OverflowError), (0, -1, OverflowError), (0, 10**100, OverflowError),
    (True, 4, TypeError), (0, False, TypeError), (0., 4, TypeError), ('0', 4, TypeError),
])
def test_invalid_bounds(data, start, stop, error):
    with pytest.raises(error):
        data.slice(start, stop)


def test_split_native_run_and_bounded_history(data):
    split = TrainTestConfig(.5).split(data)
    training = data.slice(0, split.train_stop)
    testing = data.slice(split.train_stop, split.test_stop)
    assert training.dates + testing.dates == data.dates
    universe = bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))
    native = bt.BacktestEngine(bt.BacktestConfig()).run(bt.SmaCrossoverStrategy(0, 1, 2), universe, testing)
    assert native.dates == testing.dates
    class Capture:
        def __init__(self):
            self.contexts = []
        def on_bar(self, context):
            self.contexts.append(context)
            history = context.close_history(0, context.bar_index + 1)
            np.testing.assert_array_equal(history, testing.ohlcv(0)[:context.bar_index + 1, 3])
            with pytest.raises((IndexError, ValueError)):
                context.close_history(0, context.bar_index + 2)
            return None
    capture = Capture()
    bt.BacktestEngine(bt.BacktestConfig()).run(capture, universe, testing)
    assert [c.bar_index for c in capture.contexts] == list(range(testing.num_bars))


def test_slice_outlives_temporary_source(data):
    def create():
        temporary = data.slice(0, data.num_bars)
        return temporary.slice(1, 3)
    survivor = create()
    gc.collect()
    assert survivor.dates == data.dates[1:3]
    np.testing.assert_array_equal(survivor.ohlcv('AAPL'), data.ohlcv('AAPL')[1:3])
