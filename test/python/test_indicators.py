"""Public indicator classes share the graph's numerical and missing-data contract."""
import datetime as dt
import math

import pytest
import backtesting as bt
from backtesting.indicators import Lag, RollingStd, SMA
from compare_strategies import assert_results_equal


def market(prices):
    dates = [(dt.date(2024, 1, 1) + dt.timedelta(days=i)).isoformat() for i in range(len(prices))]
    return bt.HistoricalMarketData(dates, ["TEST"], prices, prices, prices, prices, [1000.] * len(prices))


def assert_samples(actual, expected):
    assert len(actual) == len(expected)
    for left, right in zip(actual, expected):
        if right is None:
            assert left is None
        else:
            assert left == pytest.approx(right, abs=1e-12)


@pytest.mark.parametrize("kind", ["sma", "std", "lag"])
def test_static_batch_and_streaming_agree_on_missing_samples_and_reset(kind):
    values = [1., 3., None, 5., 7., 9., 11.]
    if kind == "sma":
        indicator = SMA(3)
        batch = SMA.batch(values, 3)
        expected = [None, None] + [SMA.calculate(values[i-2:i+1]) for i in range(2, len(values))]
    elif kind == "std":
        indicator = RollingStd(3, ddof=1)
        batch = RollingStd.batch(values, 3, ddof=1)
        expected = [None, None] + [RollingStd.calculate(values[i-2:i+1], ddof=1) for i in range(2, len(values))]
    else:
        indicator = Lag(2)
        batch = Lag.batch(values, 2)
        expected = [Lag.calculate(values[:i+1], periods=2) for i in range(len(values))]
    assert_samples(batch, expected)
    assert_samples([indicator.update(value) for value in values], expected)
    assert indicator.ready and indicator.value == pytest.approx(expected[-1])
    indicator.reset()
    assert indicator.value is None and not indicator.ready
    assert indicator.update(10.) is None
    if kind == "std":
        assert indicator.ddof == 1 and indicator.window == 3
    elif kind == "sma":
        assert indicator.window == 3
    else:
        assert indicator.periods == 2


@pytest.mark.parametrize("factory", [lambda: SMA(2), lambda: RollingStd(2), lambda: Lag(1)])
def test_invalid_input_leaves_previous_observations_unchanged(factory):
    indicator = factory()
    assert indicator.update(1.) is None
    for invalid in [math.inf, -math.inf, math.nan]:
        with pytest.raises(ValueError, match="Non-finite"):
            indicator.update(invalid)
    assert indicator.update(3.) == pytest.approx(1. if isinstance(indicator, (RollingStd, Lag)) else 2.)


@pytest.mark.parametrize("kind", ["sma", "std", "lag"])
def test_graph_uses_same_indicator_values_and_warmup_as_direct_api(kind):
    values = [100., 102., 105., 103., 108., 109.]
    data = market(values)
    universe = bt.InstrumentUniverse(["TEST"], bt.InstrumentRegistry(["TEST"]))
    graph = bt.GraphBuilder()
    price = graph.close("TEST")
    if kind == "sma":
        output, expected = price.sma(3), SMA.batch(values, 3)
    elif kind == "std":
        output, expected = price.rolling_std(3, ddof=1), RollingStd.batch(values, 3, ddof=1)
    else:
        output, expected = price.lag(2), Lag.batch(values, 2)
    graph.set_output({"TEST": output}, target_kind=bt.TargetKind.QUANTITIES,
                     emission_mode=bt.EmissionMode.EVERY_BAR)
    result = bt.BacktestEngine().run(graph.compile(universe), universe, data)
    actual = [None] * len(values)
    for signal in result.signals:
        actual[signal.bar_index] = signal.targets[0]
    assert_samples(actual, expected)


def test_streaming_and_stateless_sma_use_identical_execution_and_fresh_runs():
    data = market([100., 101., 102., 103., 104., 103., 101., 98., 94., 90., 100., 110.])
    universe = bt.InstrumentUniverse(["TEST"], bt.InstrumentRegistry(["TEST"]))
    engine = bt.BacktestEngine()
    execution = bt.ExecutionModel(1, 2)
    stream = bt.StatefulSmaCrossoverStrategy(0, 2, 4)
    reference = engine.run(bt.StatelessSmaCrossoverStrategy(0, 2, 4), universe, data, execution)
    actual = engine.run(stream, universe, data, execution)
    assert_results_equal(reference, actual)
    assert_results_equal(actual, engine.run(stream.fresh_instance(), universe, data, execution))
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(stream, universe, data, execution)
    assert bt.SmaCrossoverStrategy is bt.StatelessSmaCrossoverStrategy


def test_python_sma_callback_feeds_single_prices_during_warmup():
    from python_strategies import PythonSmaCrossoverStrategy

    data = market([100., 101., 102., 103., 104., 103., 101., 98., 94., 90., 100., 110.])
    universe = bt.InstrumentUniverse(["TEST"], bt.InstrumentRegistry(["TEST"]))
    engine, execution = bt.BacktestEngine(), bt.ExecutionModel(1, 2)
    callback = PythonSmaCrossoverStrategy(0, 2, 4)
    assert callback.short_window() == 2 and callback.long_window() == 4
    result = engine.run(callback, universe, data, execution)
    reference = engine.run(bt.StatefulSmaCrossoverStrategy(0, 2, 4), universe, data, execution)

    assert_results_equal(reference, result)
    assert result.signals[0].bar_index == 3
    assert result.fills[0].bar_index == 4
    assert callback.sma_short.value == pytest.approx(105.)
    assert callback.sma_long.value == pytest.approx(98.5)
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(callback, universe, data, execution)


@pytest.mark.parametrize("factory", [lambda: SMA(0), lambda: Lag(0),
    lambda: RollingStd(0), lambda: RollingStd(2, 2),
    lambda: bt.StatefulSmaCrossoverStrategy(0, 0, 3),
    lambda: bt.StatelessSmaCrossoverStrategy(0, 0, 3)])
def test_invalid_configuration_is_rejected(factory):
    with pytest.raises(ValueError):
        factory()


def test_ema_class_static_batch_and_streaming_share_configuration():
    from backtesting.indicators import EMA

    values = [10., 20., 30., 40., 50.]
    expected = [None, None, 20., 25., 31.25]
    indicator = EMA(period=3, smoothing_factor=.25)
    assert_samples([indicator.update(value) for value in values], expected)
    assert_samples(EMA.batch(values, smoothing_factor=.25, period=3), expected)
    assert EMA.calculate(values, smoothing_factor=.25, period=3) == 31.25
    assert indicator.ready and indicator.value == 31.25
    indicator.reset()
    assert not indicator.ready and indicator.value is None
    assert indicator.period == 3


@pytest.mark.parametrize("style", ["function", "function_keywords", "method", "method_keywords"])
def test_ema_dsl_exports_preserve_argument_order_and_warmup(style):
    graph = bt.GraphBuilder()
    price = graph.close("TEST")
    if style == "function":
        output = bt.ema(price, .25, 3)
    elif style == "function_keywords":
        output = bt.ema(price, smoothing_factor=.25, period=3)
    elif style == "method":
        output = price.ema(.25, 3)
    else:
        output = price.ema(smoothing_factor=.25, period=3)
    graph.set_output({"TEST": output}, target_kind=bt.TargetKind.QUANTITIES,
                     emission_mode=bt.EmissionMode.EVERY_BAR)
    data = market([10., 20., 30., 40., 50.])
    universe = bt.InstrumentUniverse(["TEST"], bt.InstrumentRegistry(["TEST"]))
    result = bt.BacktestEngine().run(graph.compile(universe), universe, data)
    assert [signal.bar_index for signal in result.signals] == [2, 3, 4]
    assert [signal.targets[0] for signal in result.signals] == [20., 25., 31.25]
