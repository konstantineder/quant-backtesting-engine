"""Python callbacks use the native engine, with independent signal references."""
import datetime as dt
import gc
import hashlib
import json
from pathlib import Path
import traceback
import weakref
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import pytest
import backtesting as bt
from compare_strategies import assert_results_equal, load_csv
from strategy_test_support import recorded_signals
from mean_reversion import mean_reversion
from sma_crossover import sma_crossover
from python_strategies import PythonMeanReversionStrategy, PythonSmaCrossoverStrategy


def market(prices, ids=("AAPL",)):
    close = np.asarray(prices, dtype=float)
    opens = close + 0.25
    dates = [(dt.date(2024, 1, 1) + dt.timedelta(days=i)).isoformat() for i in range(len(close))]
    return bt.HistoricalMarketData(dates, list(ids), opens, opens + 1, close - 1,
                                   close, np.ones_like(close) * 100000)


def universe_for(data):
    return bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))


class RecordedCallback:
    def __init__(self, strategy):
        self.strategy = strategy
        self.signals = []

    def on_bar(self, context):
        decision = self.strategy.on_bar(context)
        self.signals.append(None if decision is None else decision.values)
        return decision


def compare_three(kind, data, *, config=None, window=20, short_window=5, entry=2.0, exit=0.5):
    instrument = data.instruments[0]
    universe = universe_for(data)
    if kind == "mean":
        native = bt.MeanReversionStrategy(0, window, entry, exit)
        compiled = mean_reversion(instrument, window, entry, exit, universe)
        python = PythonMeanReversionStrategy(0, window, entry, exit)
    else:
        native = bt.SmaCrossoverStrategy(0, short_window, window)
        compiled = sma_crossover(instrument, short_window, window, universe)
        python = PythonSmaCrossoverStrategy(0, short_window, window)
    recorder = RecordedCallback(python)
    engine = bt.BacktestEngine(config or bt.BacktestConfig())
    execution = bt.ExecutionModel(commission_bps=1, slippage_bps=2)
    reference = engine.run(native, universe, data, execution)
    graph = engine.run(compiled, universe, data, execution)
    callback = engine.run(recorder, universe, data, execution)
    assert recorder.signals == recorded_signals(reference)
    assert_results_equal(reference, graph, allow_initial_flat_signal=(kind == "sma"))
    assert_results_equal(reference, callback)
    return reference


@pytest.mark.parametrize("cash_only,kind", [(False, "mean"), (False, "sma"), (True, "mean")])
def test_three_variants_match_signals_and_all_native_result_components(kind, cash_only):
    prices = [100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100,
              99,100,100,100,100,100,95,105,95,105,100,100,100,100,100]
    config = bt.BacktestConfig(
        trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY if cash_only else bt.TradingConstraintMode.UNRESTRICTED,
        financing=bt.FinancingConfig(cash_interest_rate=.01, borrowing_rate=.02, short_borrow_rate=.03,
                                    dividends=[bt.DividendPayment(0, "2024-01-13", .1)]))
    result = compare_three(kind, market(prices), config=config, window=5, short_window=2, entry=1.2, exit=.4)
    assert result.fills or result.rejections
    if cash_only and kind == "mean":
        assert result.rejections


def test_cash_only_sma_retries_rejections_while_on_change_graph_waits_for_a_change():
    prices = [100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100,
              99,100,100,100,100,100,95,105,95,105,100,100,100,100,100]
    data = market(prices)
    universe = universe_for(data)
    config = bt.BacktestConfig(
        trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY,
        financing=bt.FinancingConfig(cash_interest_rate=.01, borrowing_rate=.02, short_borrow_rate=.03,
                                    dividends=[bt.DividendPayment(0, "2024-01-13", .1)]))
    engine, execution = bt.BacktestEngine(config), bt.ExecutionModel(1, 2)
    native = engine.run(bt.SmaCrossoverStrategy(0, 2, 5), universe, data, execution)
    callback = engine.run(PythonSmaCrossoverStrategy(0, 2, 5), universe, data, execution)
    assert_results_equal(native, callback)

    class OnChangeReference:
        """Independent batch SMA reference for the graph's signal-only contract."""
        previous = None

        def on_bar(self, context):
            if context.bar_index < 4:
                return None
            history = context.close_history(0, 5).astype(np.longdouble)
            target = 1. if history[-2:].mean() > history.mean() else 0.
            if target == self.previous:
                return None
            self.previous = target
            return bt.TargetWeights([target])

    graph = engine.run(sma_crossover("AAPL", 2, 5, universe), universe, data, execution)
    assert_results_equal(graph, engine.run(OnChangeReference(), universe, data, execution))
    # The account-aware policy retries a rejected buy and succeeds on bar 12.
    assert [fill.bar_index for fill in native.fills] == [12, 15]
    assert [rejection.bar_index for rejection in native.rejections] == [10, 11, 20, 21, 25, 27]
    assert [signal.bar_index for signal in native.signals] == [9, 10, 11, 14, 19, 20, 24, 26]
    # ON_CHANGE waits for a new desired target, so none of its buys fill here.
    assert graph.fills == []
    assert [rejection.bar_index for rejection in graph.rejections] == [10, 20, 25, 27]
    assert [signal.bar_index for signal in graph.signals] == [4, 9, 14, 19, 21, 24, 25, 26, 27]


@pytest.mark.parametrize("kind", ["mean", "sma"])
@pytest.mark.parametrize("instrument", ["MSFT", "AAPL", "SPY"])
def test_three_variants_match_on_ten_year_yahoo_fixtures(kind, instrument):
    root = Path(__file__).resolve().parents[2]
    directory = root / "examples/data"
    metadata = next(entry for entry in json.loads((directory / "manifest.json").read_text())["datasets"]
                    if entry["ticker"] == instrument)
    path = directory / metadata["file"]
    assert hashlib.sha256(path.read_bytes()).hexdigest() == metadata["sha256"]
    data = load_csv(path, instrument)
    result = compare_three(kind, data)
    assert result.dates[0] == "2016-01-04"
    assert result.dates[-1] == "2025-12-31"
    assert result.num_bars >= 2500
    assert result.fills


@pytest.mark.parametrize("kind", ["mean", "sma"])
def test_three_variants_match_flat_prices_and_incomplete_warmup(kind):
    for prices in ([100.] * 30, [100., 101.]):
        result = compare_three(kind, market(prices))
        assert result.fills == []


@pytest.mark.parametrize("kind", ["mean", "sma"])
def test_three_variants_select_second_instrument_and_emit_complete_targets(kind):
    prices = [100, 100, 100, 100, 100, 90, 88, 89, 95, 101, 110, 115, 113, 108, 102, 100]
    data = market([[50, price] for price in prices], ("MSFT", "AAPL"))
    universe = universe_for(data)
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    if kind == "mean":
        native = bt.MeanReversionStrategy(1, 5, 1.2, .4)
        python = PythonMeanReversionStrategy(1, 5, 1.2, .4)
        deviation = price.rolling_std(5)
        usable = deviation > 0.
        z = (price - price.sma(5)) / bt.where(usable, deviation, 1.)
        buy, sell = z < -1.2, z > 1.2
        flatten = (z >= -.4) & (z <= .4)
        target = bt.where(buy, 1., bt.where(sell, -1., 0.))
        guard = usable & (buy | sell | flatten)
    else:
        native = bt.SmaCrossoverStrategy(1, 2, 5)
        python = PythonSmaCrossoverStrategy(1, 2, 5)
        target = bt.where(price.sma(2) > price.sma(5), 1., 0.)
        guard = None
    # Declaration order differs from universe order; callback/native use dense slots.
    graph.set_output({"AAPL": target, "MSFT": graph.constant(0.)}, emit_when=guard)
    compiled = graph.compile_plan(universe)
    recorder = RecordedCallback(python)
    engine, execution = bt.BacktestEngine(), bt.ExecutionModel(1, 2)
    result = engine.run(native, universe, data, execution)
    assert_results_equal(result, engine.run(bt.GraphStrategy(compiled), universe, data, execution),
                         allow_initial_flat_signal=(kind == "sma"))
    assert_results_equal(result, engine.run(recorder, universe, data, execution))
    assert recorder.signals == recorded_signals(result)
    assert result.fills and all(fill.instrument == 1 for fill in result.fills)


def test_context_is_bounded_retained_and_history_arrays_own_their_memory():
    class Capture:
        def __init__(self):
            self.contexts = []
            self.histories = []

        def on_bar(self, context):
            self.contexts.append(context)
            assert context.num_instruments == 2
            assert context.instruments == ["AAPL", "MSFT"]
            assert context.instrument_index("MSFT") == 1
            assert context.close(1) == context.close("MSFT")
            assert context.bar("MSFT").close == context.close(1)
            assert context.bar(0).open == context.close(0) + .25
            with pytest.raises(IndexError):
                context.close(0, context.bar_index + 1)
            with pytest.raises(IndexError):
                context.bar(0, context.bar_index + 1)
            with pytest.raises(IndexError):
                context.close_history(0, context.bar_index + 2)
            with pytest.raises(ValueError):
                context.close_history(0, 0)
            with pytest.raises(IndexError):
                context.close(2)
            with pytest.raises(IndexError):
                context.close_history(2, 1)
            with pytest.raises((TypeError, IndexError)):
                context.close(0, -1)
            history = context.close_history("MSFT", context.bar_index + 1)
            self.histories.append(history)
            assert history.flags.owndata
            return None

    data = market([[100, 200], [101, 202], [102, 204]], ("AAPL", "MSFT"))
    callback = Capture()
    bt.BacktestEngine().run(callback, universe_for(data), data)
    del data
    gc.collect()
    first, last = callback.contexts[0], callback.contexts[-1]
    assert first.bar_index == 0 and first.date == "2024-01-01"
    assert first.close("MSFT") == 200
    with pytest.raises(IndexError):
        first.close_history(0, 2)
    np.testing.assert_array_equal(last.close_history(1, 2, lookback=1), [200, 202])
    np.testing.assert_array_equal(callback.histories[-1], [200, 202, 204])
    callback.histories[-1][:] = -1
    assert last.close(1) == 204  # No mutable view into engine data.
    with pytest.raises(AttributeError):
        first.bar_index = 2
    bar = last.bar(0)
    with pytest.raises(AttributeError):
        bar.close = 0


def test_quantity_targets_hold_flatten_and_multi_instrument_order_match_graph():
    class Pair:
        def on_bar(self, context):
            if context.bar_index == 0:
                return bt.TargetQuantities([-2, 3])
            if context.bar_index == 2:
                return bt.TargetQuantities([0, 0])
            return None

    data = market([[100, 200], [101, 201], [102, 202], [103, 203]], ("AAPL", "MSFT"))
    universe = universe_for(data)
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    graph.set_output({"MSFT": bt.where(price < 102, 3., 0.), "AAPL": bt.where(price < 102, -2., 0.)},
                     target_kind=bt.TargetKind.QUANTITIES)
    engine, execution = bt.BacktestEngine(), bt.ExecutionModel(1, 2)
    result = engine.run(Pair(), universe, data, execution)
    expected = engine.run(bt.GraphStrategy(graph.compile_plan(universe)), universe, data, execution)
    assert_results_equal(result, expected)
    assert [fill.bar_index for fill in result.fills] == [1, 1, 3, 3]
    assert [fill.quantity for fill in result.fills] == [-2., 3., 2., -3.]
    assert len(bt.TargetWeights([1.])) == 1
    assert bt.TargetQuantities([1., 2.])[-1] == 2.
    with pytest.raises(IndexError):
        _ = bt.TargetWeights([1.])[1]


def test_callback_lifetime_and_state_are_caller_owned():
    class Once:
        def __init__(self):
            self.calls = 0

        def on_bar(self, context):
            self.calls += 1
            return bt.TargetWeights([.5]) if self.calls == 1 else None

    data = market([100, 101, 102])
    engine, universe = bt.BacktestEngine(), universe_for(data)
    callback = Once()
    reference = weakref.ref(callback)
    strategy = callback
    assert engine.run(strategy, universe, data).fills
    assert engine.run(strategy, universe, data).fills == []
    assert reference().calls == 6
    assert engine.run(Once(), universe, data).fills
    del strategy, callback
    gc.collect()
    assert reference() is None


def test_python_exceptions_preserve_traceback_and_abort_run():
    class StrategyError(RuntimeError):
        pass

    class Broken:
        def __init__(self):
            self.calls = []

        def on_bar(self, context):
            self.calls.append(context.bar_index)
            if context.bar_index == 1:
                raise StrategyError("intentional callback failure")
            return bt.TargetWeights([.5])

    data = market([100, 101, 102])
    callback = Broken()
    engine, universe = bt.BacktestEngine(), universe_for(data)
    with pytest.raises(StrategyError, match="intentional callback failure") as caught:
        engine.run(callback, universe, data)
    assert "on_bar" in [frame.name for frame in traceback.extract_tb(caught.value.__traceback__)]
    assert callback.calls == [0, 1]
    assert engine.run(PythonSmaCrossoverStrategy(0, 1, 2), universe, data).fills


@pytest.mark.parametrize("callback", [object(), None, type("Bad", (), {"on_bar": 42})()])
def test_adapter_rejects_missing_or_noncallable_on_bar(callback):
    data = market([100, 101])
    with pytest.raises(TypeError, match="callable on_bar"):
        bt.BacktestEngine().run(callback, universe_for(data), data)


def test_callback_run_rejects_none_market_data():
    data = market([100, 101])
    strategy = PythonSmaCrossoverStrategy(0, 1, 2)
    with pytest.raises(TypeError):
        bt.BacktestEngine().run(strategy, universe_for(data), None)


@pytest.mark.parametrize("kind", ["mean", "sma", "graph"])
def test_native_overloads_take_precedence_over_generic_python_callback(kind):
    # A Python subclass exposes a deliberately failing callback. Native dispatch
    # must still call the native policy, never the generic on_bar adapter.
    base = {"mean": bt.MeanReversionStrategy, "sma": bt.SmaCrossoverStrategy,
            "graph": bt.GraphStrategy}[kind]

    class NativeWithCallbackTrap(base):
        def on_bar(self, context):
            raise AssertionError("Generic callback intercepted a native strategy")

    data = market([100, 100, 100, 90, 100, 110, 100, 90, 100])
    universe = universe_for(data)
    if kind == "mean":
        strategy, reference = NativeWithCallbackTrap(0, 3, 1., .4), base(0, 3, 1., .4)
    elif kind == "sma":
        strategy, reference = NativeWithCallbackTrap(0, 1, 3), base(0, 1, 3)
    else:
        graph = bt.GraphBuilder()
        graph.set_output({"AAPL": graph.constant(.5)})
        compiled = graph.compile_plan(universe)
        strategy, reference = NativeWithCallbackTrap(compiled), base(compiled)
    engine = bt.BacktestEngine()
    assert_results_equal(engine.run(strategy, universe, data), engine.run(reference, universe, data))


def test_python_wrapper_is_not_part_of_public_api():
    assert not hasattr(bt, "PythonStrategy")
    assert not hasattr(bt._backtesting, "PythonStrategy")


def test_compiled_plan_run_has_fresh_state_and_preserves_explicit_instances():
    data = market([100, 101, 102, 103])
    universe = universe_for(data)
    builder = bt.GraphBuilder()
    weight = builder.parameter("weight", default=.5)
    builder.set_output({"AAPL": weight.sma(2)})
    compiled = builder.compile_plan(universe)
    engine, execution = bt.BacktestEngine(), bt.ExecutionModel(1, 2)
    explicit = bt.GraphStrategy(compiled)
    expected = engine.run(explicit, universe, data, execution)
    assert expected.fills
    for _ in range(2):
        assert_results_equal(expected, engine.run(compiled, universe, data, execution))
    # Running the plan did not reset or replace the caller-owned instance.
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(explicit, universe, data, execution)
    overridden = engine.run(bt.GraphStrategy(compiled, overrides={"weight": .25}), universe, data, execution)
    assert overridden.fills[0].quantity != expected.fills[0].quantity


def test_compiled_plan_can_run_again_after_an_evaluation_failure():
    data = market([100, 101, 102])
    universe = universe_for(data)
    builder = bt.GraphBuilder()
    price = builder.close("AAPL").sma(2)
    builder.set_output({"AAPL": 1. / (price - 100.5)}, target_kind=bt.TargetKind.QUANTITIES)
    compiled = builder.compile_plan(universe)
    engine = bt.BacktestEngine()
    with pytest.raises(ValueError, match="Division by zero"):
        engine.run(compiled, universe, data)
    valid = market([102, 103, 104])
    assert_results_equal(engine.run(compiled, universe, valid),
                         engine.run(bt.GraphStrategy(compiled), universe, valid))


@pytest.mark.parametrize("target, error", [([1.], TypeError), (True, TypeError),
    (bt.TargetWeights([]), ValueError), (bt.TargetQuantities([float("nan")]), ValueError),
    (bt.TargetWeights([float("inf")]), ValueError)])
def test_callback_return_contract_and_native_target_validation(target, error):
    class Invalid:
        def on_bar(self, context):
            return target

    data = market([100, 101])
    with pytest.raises(error):
        bt.BacktestEngine().run(Invalid(), universe_for(data), data)


def test_independent_callback_runs_can_share_engine_and_data_from_python_threads():
    data = market([100, 101, 99, 103, 104, 100, 99, 102])
    engine, universe = bt.BacktestEngine(), universe_for(data)

    def run():
        return engine.run(PythonSmaCrossoverStrategy(0, 2, 3), universe, data)

    expected = run()
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda _: run(), range(4)))
    for result in results:
        assert_results_equal(expected, result)


def test_compile_returns_strategy_and_fresh_instance_resets_runtime_with_overrides():
    data = market([100, 101, 102, 103])
    universe = universe_for(data)
    builder = bt.GraphBuilder()
    builder.set_output({"AAPL": builder.parameter("weight", default=.5).sma(2)})
    direct = builder.compile(universe)
    assert isinstance(direct, bt.GraphStrategy)
    plan = builder.compile_plan(universe)
    assert isinstance(plan, bt.CompiledStrategy)
    strategy = bt.GraphStrategy(plan, overrides={"weight": .25})
    engine = bt.BacktestEngine()
    expected = engine.run(strategy, universe, data)
    del builder, plan
    gc.collect()
    for _ in range(2):
        assert_results_equal(expected, engine.run(strategy.fresh_instance(), universe, data))
    assert expected.fills[0].quantity != engine.run(direct, universe, data).fills[0].quantity
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(strategy, universe, data)


def test_fresh_graph_instance_recovers_after_failure_and_preserves_parameters():
    invalid, valid = market([100, 101, 102]), market([102, 103, 104])
    universe = universe_for(invalid)
    builder = bt.GraphBuilder()
    price = builder.close("AAPL").sma(2)
    builder.set_output({"AAPL": builder.parameter("size", default=1.) / (price - 100.5)},
                       target_kind=bt.TargetKind.QUANTITIES)
    plan = builder.compile_plan(universe)
    strategy = bt.GraphStrategy(plan, overrides={"size": 2.})
    engine = bt.BacktestEngine()
    with pytest.raises(ValueError, match="Division by zero"):
        engine.run(strategy, universe, invalid)
    recovered = engine.run(strategy.fresh_instance(), universe, valid)
    assert_results_equal(recovered,
                         engine.run(bt.GraphStrategy(plan, overrides={"size": 2.}), universe, valid))
    assert recovered.fills[0].quantity == 1.
