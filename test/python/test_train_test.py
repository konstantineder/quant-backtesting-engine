from datetime import date, timedelta

import numpy as np
import pytest
import backtesting as bt
from backtesting.optimization import TrainTestConfig, TrainTestSplit


def data_with_bars(count):
    dates = [(date(2016, 1, 1) + timedelta(days=i)).isoformat() for i in range(count)]
    prices = np.full(count, 100.)
    return bt.HistoricalMarketData(dates, ['MSFT'], prices, prices, prices, prices, np.ones(count))


@pytest.mark.parametrize('count, fraction, boundary', [(2514, .8, 2011), (11, .6, 6), (4, .5, 2)])
def test_boundaries_and_slices(count, fraction, boundary):
    data = data_with_bars(count)
    config = TrainTestConfig(fraction)
    split = config.split(data)
    assert split == TrainTestSplit(boundary, count)
    assert config.split(data) == split
    assert split.train_slice == slice(0, boundary)
    assert split.test_slice == slice(boundary, count)
    indices = list(range(count))
    assert indices[split.train_slice] + indices[split.test_slice] == indices
    assert not set(indices[split.train_slice]) & set(indices[split.test_slice])
    assert data.num_bars == count
    assert type(config.train_fraction) is float


@pytest.mark.parametrize('fraction', [0, 1, -1, 2, 10**400, -.1, 1.1, float('nan'), float('inf'), -float('inf')])
def test_invalid_fraction_range(fraction):
    with pytest.raises(ValueError):
        TrainTestConfig(fraction)


@pytest.mark.parametrize('fraction', [True, False, '0.8', None, [], complex(.8)])
def test_invalid_fraction_type(fraction):
    with pytest.raises(TypeError):
        TrainTestConfig(fraction)


@pytest.mark.parametrize('train, stop, error', [
    (True, 4, TypeError), (2, True, TypeError), (2.0, 4, TypeError), (2, '4', TypeError),
    (-1, 4, ValueError), (0, 4, ValueError), (1, 4, ValueError),
    (2, 3, ValueError), (3, 3, ValueError), (4, 3, ValueError),
])
def test_invalid_boundaries(train, stop, error):
    with pytest.raises(error):
        TrainTestSplit(train, stop)


@pytest.mark.parametrize('count, fraction', [(3, .5), (4, .8), (10, .1), (10, .99)])
def test_insufficient_periods(count, fraction):
    with pytest.raises(ValueError, match='two observations'):
        TrainTestConfig(fraction).split(data_with_bars(count))


def test_default_and_invalid_data():
    config = TrainTestConfig()
    assert config.train_fraction == .8
    for data in (None, [], object()):
        with pytest.raises(TypeError, match='HistoricalMarketData'):
            config.split(data)
