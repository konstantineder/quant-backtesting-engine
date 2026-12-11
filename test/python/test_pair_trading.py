"""Rolling OLS pair signals and their execution through the native engine."""
import numpy as np
import pytest
import backtesting as bt
from python_strategies import PythonMeanReversionPairtradingStrategy


def run_pair(y, x, *, slots=(0, 1), config=None, **kwargs):
    close = np.column_stack((y, x)).astype(float)
    if slots == (2, 0):
        close = np.column_stack((x, np.full(len(x), 50.), y))
    ids = [f"ASSET{i}" for i in range(close.shape[1])]
    data = bt.HistoricalMarketData(
        [f"2024-01-{i + 1:02d}" for i in range(len(x))], ids,
        close, close, close, close, np.ones_like(close) * 100000)
    universe = bt.InstrumentUniverse(ids, bt.InstrumentRegistry(ids))
    strategy = PythonMeanReversionPairtradingStrategy(*slots, **kwargs)

    class Recorder:
        def __init__(self):
            self.signals = []

        def on_bar(self, context):
            decision = strategy.on_bar(context)
            assert decision is None or isinstance(decision, bt.TargetQuantities)
            self.signals.append(None if decision is None else decision.values)
            return decision

    recorder = Recorder()
    result = bt.BacktestEngine(config or bt.BacktestConfig()).run(recorder, universe, data, bt.ExecutionModel(1, 2))
    return recorder.signals, result


def lifecycle_prices(beta, direction):
    # First four residuals have zero mean, variance 1 and zero covariance with x.
    x = np.arange(10., 18.)
    y = list(100 + beta * x[:4] + np.array([1., -1., -1., 1.]))
    y.append(100 + beta * x[4] + direction * 5.)
    # An opposite entry signal must HOLD an already open position. Use an
    # independent polyfit reference to construct it and later zero-z exit bars.
    slope, intercept = np.polyfit(x[1:5], y[1:5], 1)
    y.append(slope * x[5] + intercept - direction * 20.)
    for bar in (6, 7):
        slope, intercept = np.polyfit(x[bar - 4:bar], y[bar - 4:bar], 1)
        y.append(slope * x[bar] + intercept)
    return y, x


@pytest.mark.parametrize("beta", [2., -2.])
@pytest.mark.parametrize("direction", [-1, 1])
@pytest.mark.parametrize("slots", [(0, 1), (2, 0)])
def test_prior_window_hedge_direction_hold_and_exit(beta, direction, slots):
    y, x = lifecycle_prices(beta, direction)
    signals, result = run_pair(y, x, slots=slots, window=4, entry=2., exit=.25)
    assert signals[:4] == [None] * 4
    expected = [0.] * len(signals[4])
    expected[slots[0]], expected[slots[1]] = -direction, direction * beta
    np.testing.assert_allclose(signals[4], expected, atol=1e-12)
    assert signals[5] is None  # Changed beta/opposite signal causes no rebalance.
    assert signals[6] == [0.] * len(expected)
    assert signals[7] is None  # Already flat; no repeated FLATTEN.
    assert [fill.bar_index for fill in result.fills] == [5, 5, 7, 7]
    for bar, sign in ((5, 1), (7, -1)):
        quantities = {fill.instrument: fill.quantity for fill in result.fills if fill.bar_index == bar}
        assert quantities[slots[0]] == pytest.approx(sign * expected[slots[0]])
        assert quantities[slots[1]] == pytest.approx(sign * expected[slots[1]])
    assert result.final_valuation.position_market_value == pytest.approx(0.)
    assert result.final_valuation.total_fees > 0


@pytest.mark.parametrize("case", ["constant_x", "perfect_fit", "warmup"])
def test_unavailable_regressions_hold(case):
    x = np.arange(10., 18.)
    y = 100 + 2 * x
    if case == "constant_x":
        x[:] = 10.
    elif case == "warmup":
        x, y = x[:4], y[:4]
    signals, result = run_pair(y, x, window=4)
    assert signals == [None] * len(x)
    assert not result.fills


@pytest.mark.parametrize("kwargs", [
    {"window": 2}, {"entry": 0.5, "exit": 0.5}, {"exit": -1.},
    {"entry": float("inf")}, {"exit": float("nan")},
    {"instrument_index1": 0, "instrument_index2": 0},
])
def test_invalid_pair_configuration_is_rejected(kwargs):
    with pytest.raises(ValueError):
        PythonMeanReversionPairtradingStrategy(**kwargs)


def test_instrument_indices_are_validated_even_during_warmup():
    class Context:
        num_instruments = 2
        bar_index = 0

    for indices in ((-1, 1), (0, 2)):
        with pytest.raises(IndexError):
            PythonMeanReversionPairtradingStrategy(*indices).on_bar(Context())


def test_rejected_pair_entry_does_not_create_a_phantom_position():
    y, x = lifecycle_prices(2., -1)
    config = bt.BacktestConfig(initial_cash=1., trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY)
    signals, result = run_pair(y, x, config=config, window=4, entry=2., exit=.25)
    assert not result.fills
    assert result.rejections
    assert signals[4][0] == 1.
    # Both legs were rejected. A later opposite entry is allowed while flat.
    assert signals[5][0] == -1.
