import datetime as dt
import gc
import math
from pathlib import Path
import threading
import time

import numpy as np
import pytest
import backtesting as bt
from mean_reversion import mean_reversion, zscore
from strategy_test_support import run_signals


def market(prices, *, ids=("AAPL",), opens=None):
    close = np.asarray(prices, dtype=float)
    opening = close.copy() if opens is None else np.asarray(opens, dtype=float)
    dates = [(dt.date(2024, 1, 1) + dt.timedelta(days=i)).isoformat() for i in range(len(close))]
    return bt.HistoricalMarketData(dates, list(ids), opening, np.maximum(opening, close),
                                   np.minimum(opening, close), close, np.ones_like(close) * 1000000)


def universe_for(data):
    return bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))


def compile_for_ids(graph, ids):
    return graph.compile_plan(bt.InstrumentUniverse(list(ids), bt.InstrumentRegistry(list(ids))))


def plan(graph, expression, ids=("AAPL",)):
    graph.set_output({ids[0]: expression})
    return compile_for_ids(graph, ids)


def test_compile_plan_with_universe_keeps_plan_alive_and_supports_overrides():
    data = market([100, 110, 120])
    universe = universe_for(data)
    builder = bt.GraphBuilder()
    builder.set_output({"AAPL": builder.parameter("weight", default=0.0)})
    compiled = builder.compile_plan(universe)
    assert isinstance(compiled, bt.CompiledStrategy)
    strategy = bt.GraphStrategy(compiled, overrides={"weight": 0.5})
    del builder, compiled
    gc.collect()
    result = bt.BacktestEngine().run(strategy, universe, data)
    assert result.num_bars == 3
    assert result.fills


def test_literal_types_parameter_types_and_overflow():
    graph = bt.GraphBuilder()
    integer = graph.constant(2)
    real = graph.constant(2.0)
    flag = graph.constant(True)
    parameter = graph.parameter("window", default=5)
    compiled = plan(graph, integer)
    row = compiled.evaluate(market([100]), overrides={"window": 7})[0]
    assert type(row[integer.node_id]) is int
    assert type(row[real.node_id]) is float
    assert type(row[flag.node_id]) is bool
    assert row[parameter.node_id] == 7
    with pytest.raises(ValueError):
        compiled.evaluate(market([100]), overrides={"window": 7.0})
    with pytest.raises(OverflowError):
        graph.constant(2**80)
    with pytest.raises(TypeError):
        graph.constant("2")


def test_operators_and_reflected_operands():
    graph = bt.GraphBuilder()
    x = graph.constant(2.0)
    flag = graph.constant(True)
    expressions = [x + 3, 3 + x, x - 3, 3 - x, x * 3, 3 * x, x / 4, 4 / x,
                   x == 2, 2 == x, x != 3, 3 != x, x < 3, 1 < x, x <= 2, 3 <= x,
                   x > 1, 3 > x, x >= 3, 2 >= x, flag & False, False & flag,
                   flag | False, False | flag, ~flag, -x, flag.where(1, 2.0)]
    expected = [5., 5., -1., 1., 6., 6., .5, 2., True, True, True, True, True, True,
                True, False, True, True, False, True, False, False, True, True, False, -2., 1.]
    row = plan(graph, x).evaluate(market([100]))[0]
    assert [row[e.node_id] for e in expressions] == expected
    with pytest.raises(TypeError, match="truth value"):
        bool(x)


def test_cross_graph_rejection_does_not_mutate_and_output_checks_ownership():
    a, b = bt.GraphBuilder(), bt.GraphBuilder()
    x, y = a.constant(1.0), b.constant(2.0)
    condition = x > 0
    before = a.num_nodes, b.num_nodes
    with pytest.raises(ValueError):
        x + y
    with pytest.raises(ValueError):
        bt.where(condition, y, 0)
    with pytest.raises(ValueError):
        condition.where(0, y)
    with pytest.raises(ValueError):
        a.set_output({"AAPL": y})
    assert (a.num_nodes, b.num_nodes) == before
    a.set_output({"AAPL": x})
    with pytest.raises(ValueError):
        a.set_output({"AAPL": x}, emit_when=y)
    assert run_signals(compile_for_ids(a, ["AAPL"]), market([100])) == [[1.0]]


@pytest.mark.parametrize("name,args,kwargs", [
    ("lag", (), {"periods": 2}), ("sma", (3,), {}),
    ("rolling_std", (3,), {"ddof": 1}), ("returns", (), {"periods": 1}),
])
def test_functional_and_method_time_series_equivalence(name, args, kwargs):
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    functional = getattr(bt, name)(price, *args, **kwargs)
    method = getattr(price, name)(*args, **kwargs)
    compiled = plan(graph, functional)
    for row in compiled.evaluate(market([100, 102, 106, 104, 110])):
        assert row[functional.node_id] == row[method.node_id]


def test_defaults_nested_indicators_and_lifetime():
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    previous = price.lag()
    smoothed = bt.sma(price.returns(), window=2)
    z = zscore(price, window=3)
    compiled = plan(graph, smoothed)
    del graph
    gc.collect()
    # The expression still owns the original builder state.
    extra = price.sma(2) + previous
    assert isinstance(extra, bt.Expression)
    values = compiled.evaluate(market([100, 102, 106, 104]))
    assert values[0][previous.node_id] is None
    assert values[1][previous.node_id] == 100
    assert values[1][smoothed.node_id] is None
    assert values[2][smoothed.node_id] == pytest.approx(((102 / 100 - 1) + (106 / 102 - 1)) / 2)
    assert values[2][z.node_id] == pytest.approx((106 - np.mean([100, 102, 106])) / np.std([100, 102, 106]))
    assert compiled.num_nodes <= extra.node_id


def test_config_and_numerical_errors_keep_existing_contract():
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    before = graph.num_nodes
    for operation in (lambda: price.lag(0), lambda: price.sma(0),
                      lambda: price.rolling_std(2, ddof=2), lambda: price.returns(0)):
        with pytest.raises(ValueError):
            operation()
        assert graph.num_nodes == before
    raw = zscore(price, 3)
    compiled = plan(graph, raw)
    # Raw division retains its exception semantics; protected strategies HOLD.
    with pytest.raises(ValueError, match="Division by zero"):
        compiled.evaluate(market([100, 100, 100]))
    with pytest.raises(ValueError, match="Division by zero"):
        compiled.evaluate(market([100, 100, 100]))
    assert compiled.evaluate(market([100, 102, 104]))[2][raw.node_id] is not None


def test_market_data_copies_inputs_validates_shape_dates_and_alignment():
    prices = np.array([100., 101.])
    data = market(prices)
    prices[:] = 0
    graph = bt.GraphBuilder()
    price = graph.close("AAPL")
    compiled = plan(graph, price)
    assert compiled.evaluate(data)[0][price.node_id] == 100
    with pytest.raises(ValueError):
        compiled.evaluate(market([100], ids=("MSFT",)))
    with pytest.raises(ValueError):
        bt.HistoricalMarketData(["2024-02-30"], ["AAPL"], [100], [100], [100], [100], [1])
    with pytest.raises(ValueError):
        bt.HistoricalMarketData(["2024-01-01"], ["AAPL"], [100, 101], [100], [100], [100], [1])
    with pytest.raises(ValueError):
        market([math.nan])


def test_multi_instrument_output_order_quantities_and_cash_constraints():
    graph = bt.GraphBuilder()
    # Reverse declaration order relative to universe column order.
    graph.set_output({"MSFT": graph.constant(3), "AAPL": graph.constant(-2)}, target_kind=bt.TargetKind.QUANTITIES)
    compiled = compile_for_ids(graph, ["AAPL", "MSFT"])
    data = market([[100, 200], [101, 201], [102, 202]], ids=("AAPL", "MSFT"))
    assert run_signals(compiled, data) == [[-2.0, 3.0], None, None]
    universe = universe_for(data)
    engine = bt.BacktestEngine()
    result = engine.run(bt.GraphStrategy(compiled), universe, data)
    assert [fill.quantity for fill in result.fills] == [-2., 3.]
    assert result.final_valuation.position_market_value == 402.
    assert all(fill.bar_index == 1 for fill in result.fills)
    cash_engine = bt.BacktestEngine(bt.BacktestConfig(trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY))
    assert cash_engine.run(bt.GraphStrategy(compiled), universe, data).num_rejections == 1


def test_mean_reversion_native_python_equivalence_and_repeated_runs():
    prices = [100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100,
              99,100,100,100,100,100,95,105,95,105,100,100,100,100,100]
    data = market(prices, opens=np.asarray(prices) + .25)
    python = mean_reversion("AAPL", window=5, entry=1.2, exit=.4)
    native = bt.MeanReversionStrategy(instrument_index=0, window=5, entry=1.2, exit=.4)
    assert run_signals(python, data) == run_signals(native, data)
    signals = run_signals(python, data)
    assert signals[:5] == [None] * 5
    assert [signal[0] for signal in signals if signal] == [1, -1, 0, 1, 0, 1, -1, 0]
    engine, universe, execution = bt.BacktestEngine(), universe_for(data), bt.ExecutionModel(2, 3)
    result = engine.run(python.fresh_instance(), universe, data, execution)
    reference = engine.run(native, universe, data, execution)
    repeated = engine.run(python.fresh_instance(), universe, data, execution)
    from compare_strategies import assert_results_equal
    assert_results_equal(result, reference)
    assert_results_equal(result, repeated)
    fills = lambda r: [(f.order_id, f.instrument, f.quantity, f.price, f.fee, f.bar_index, f.date) for f in r.fills]
    assert fills(result) == fills(reference) == fills(repeated)
    assert result.fills[0].bar_index == 6
    assert result.fills[0].price == pytest.approx((prices[6] + .25) * 1.0003)
    assert result.final_valuation.net_pnl == pytest.approx(result.equity_curve[-1] - 100000)
    assert result.final_valuation.total_fees == pytest.approx(sum(fill.fee for fill in result.fills))
    assert result.metrics.num_bars == len(prices)


def test_zero_variance_protection_and_no_python_runtime_callbacks():
    calls = []
    def indicator(price):
        calls.append("build")
        return price.sma(3)
    graph = bt.GraphBuilder()
    expression = indicator(graph.close("AAPL"))
    compiled = plan(graph, expression)
    del indicator, expression, graph
    gc.collect()
    engine = bt.BacktestEngine()
    first, second = market([100] * 10), market([101] * 10)
    engine.run(bt.GraphStrategy(compiled), universe_for(first), first)
    engine.run(bt.GraphStrategy(compiled), universe_for(second), second)
    assert calls == ["build"]
    protected = mean_reversion(window=5, entry=1.2, exit=.4)
    data = market([100] * 20)
    result = engine.run(protected.fresh_instance(), universe_for(data), data)
    assert not result.fills
    assert result.equity_curve == [100000.] * 20
    assert run_signals(protected, market([100] * 20)) == [None] * 20


@pytest.mark.parametrize("kind", ["graph", "compiled", "mean_reversion", "sma"])
def test_native_calls_release_gil(kind):
    # A worker samples during a single long native call. A long Python switch
    # interval prevents passing solely through Python scheduling before entry.
    import sys
    compiled = (mean_reversion(window=20) if kind in ("graph", "compiled") else
                bt.MeanReversionStrategy(instrument_index=0, window=20) if kind == "mean_reversion" else
                bt.SmaCrossoverStrategy(instrument_index=0, short_window=5, long_window=20))
    data = market([100 + (i % 31) for i in range(50000)])
    engine, universe = bt.BacktestEngine(), universe_for(data)
    if kind == "compiled":
        builder = bt.GraphBuilder()
        builder.set_output({"AAPL": bt.where(builder.close("AAPL").sma(20) > 110., 1., 0.)})
        compiled = builder.compile_plan(universe)
    instance = compiled
    start, stop = threading.Event(), threading.Event()
    stamps = []
    def worker():
        start.wait()
        while not stop.is_set():
            stamps.append(time.perf_counter())
            time.sleep(.001)
    thread = threading.Thread(target=worker)
    thread.start()
    previous = sys.getswitchinterval()
    try:
        sys.setswitchinterval(10)
        before = time.perf_counter()
        start.set()
        engine.run(instance, universe, data)
        after = time.perf_counter()
    finally:
        stop.set()
        thread.join()
        sys.setswitchinterval(previous)
    assert any(before < stamp < after for stamp in stamps)


def test_frozen_yahoo_daily_data_native_strategies_match_python_graphs():
    import csv
    import hashlib
    import json
    directory = Path(__file__).resolve().parents[2] / "examples/data"
    manifest = json.loads((directory / "manifest.json").read_text())
    metadata = next(entry for entry in manifest["datasets"] if entry["ticker"] == "MSFT")
    path = directory / metadata["file"]
    assert hashlib.sha256(path.read_bytes()).hexdigest() == metadata["sha256"]
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    fields = {name.lower(): [float(row[name]) for row in rows] for name in ("Open", "High", "Low", "Close", "Volume")}
    data = bt.HistoricalMarketData([row["Date"] for row in rows], ["MSFT"], **fields)
    engine, universe, execution = bt.BacktestEngine(), universe_for(data), bt.ExecutionModel(1, 2)
    native = engine.run(bt.MeanReversionStrategy(instrument_index=0), universe, data, execution)
    python = engine.run(mean_reversion("MSFT"), universe, data, execution)
    assert len(rows) == metadata["rows"] >= 2400
    assert (dt.date.fromisoformat(rows[-1]["Date"]) - dt.date.fromisoformat(rows[0]["Date"])).days >= 10 * 365 - 7
    assert native.equity_curve == python.equity_curve
    from compare_strategies import assert_results_equal
    assert_results_equal(native, python)
    assert [(f.quantity, f.price, f.fee, f.bar_index) for f in native.fills] == [
        (f.quantity, f.price, f.fee, f.bar_index) for f in python.fills]
    from compare_strategies import assert_equivalent
    from sma_crossover import sma_crossover
    assert_equivalent(bt.MeanReversionStrategy(0), mean_reversion("MSFT"), data,
                      commission_bps=1, slippage_bps=2)
    assert_equivalent(bt.SmaCrossoverStrategy(0, 5, 20), sma_crossover("MSFT"), data,
                      commission_bps=1, slippage_bps=2)


def reference_accounting(prices, *, window=5, entry=1.2, exit=.4):
    """Independent batch-statistics, next-bar-fill and average-cost reference."""
    import statistics
    cash, quantity, average, realized, fees, pending = 100000., 0., 0., 0., 0., 0.
    previous = None
    equity_curve = []
    fills, signals = [], []
    for bar, close in enumerate(prices):
        if pending:
            execution = (close + .25) * (1.0003 if pending > 0 else .9997)
            fee = abs(pending) * execution * .0002
            fills.append((bar, pending, execution, fee))
            following = quantity + pending
            if quantity == 0 or quantity * pending > 0:
                average = (abs(quantity) * average + abs(pending) * execution) / (abs(quantity) + abs(pending))
            else:
                realized += min(abs(quantity), abs(pending)) * (execution - average) * (1 if quantity > 0 else -1)
                if quantity * following < 0:
                    average = execution
                elif following == 0:
                    average = 0.
            cash -= pending * execution + fee
            quantity = following
            fees += fee
            pending = 0.
        equity = cash + quantity * close
        equity_curve.append(equity)
        target = None
        if bar >= window - 1:
            samples = prices[bar - window + 1:bar + 1]
            deviation = statistics.pstdev(samples)
            if deviation:
                z = (close - statistics.mean(samples)) / deviation
                target = 1. if z < -entry else -1. if z > entry else 0. if -exit <= z <= exit else None
        if target is not None and target != previous:
            desired = target * equity / close
            if abs(desired - quantity) > 1e-12 * max(1., abs(desired)):
                pending = desired - quantity
            previous = target
            signals.append([target])
        else:
            signals.append(None)
    final = {"cash": cash, "position_market_value": quantity * prices[-1],
             "realized_pnl": realized, "unrealized_pnl": quantity * (prices[-1] - average),
             "total_fees": fees, "equity": equity_curve[-1]}
    return equity_curve, fills, signals, final


def test_native_and_graph_mean_reversion_against_python_accounting_reference():
    from compare_strategies import assert_equivalent
    prices = [100,100,100,100,100,90,88,89,95,101,110,115,113,108,102,100,
              99,100,100,100,100,100,95,105,95,105,100,100,100,100,100]
    data = market(prices, opens=np.asarray(prices) + .25)
    native = bt.MeanReversionStrategy(0, 5, 1.2, .4)
    graph = mean_reversion(window=5, entry=1.2, exit=.4)
    result = assert_equivalent(native, graph, data, commission_bps=2, slippage_bps=3)
    equity, fills, signals, final = reference_accounting(prices)
    assert run_signals(native, data) == run_signals(graph, data) == signals
    np.testing.assert_allclose(result.equity_curve, equity, atol=1e-7, rtol=1e-12)
    for field, expected in final.items():
        assert getattr(result.final_valuation, field) == pytest.approx(expected, abs=1e-7)
    np.testing.assert_allclose([(f.bar_index, f.quantity, f.price, f.fee) for f in result.fills], fills, atol=1e-8, rtol=1e-12)


def test_native_strategy_configuration_fresh_instances_and_validation():
    native = bt.MeanReversionStrategy(0, 5, 1.2, .4)
    assert (native.instrument_index, native.window, native.entry, native.exit) == (0, 5, 1.2, .4)
    fresh = native.fresh_instance()
    assert (fresh.instrument_index, fresh.window, fresh.entry, fresh.exit) == (0, 5, 1.2, .4)
    sma = bt.SmaCrossoverStrategy(0, 2, 5)
    assert (sma.instrument_index, sma.short_window, sma.long_window) == (0, 2, 5)
    assert sma.fresh_instance().long_window == 5
    for strategy in (native, sma):
        data = market([100, 100, 100, 100, 100, 90, 110, 100])
        assert run_signals(strategy, data) == run_signals(strategy, data)
        engine, universe = bt.BacktestEngine(), universe_for(data)
        first = engine.run(strategy.fresh_instance(), universe, data)
        repeated = engine.run(strategy.fresh_instance(), universe, data)
        assert first.equity_curve == repeated.equity_curve
    for kwargs in ({"window": 1}, {"entry": .5, "exit": .5}, {"exit": -1}, {"entry": math.nan}, {"exit": math.inf}):
        with pytest.raises(ValueError):
            bt.MeanReversionStrategy(**kwargs)
    for windows in ((0, 5), (5, 5), (6, 5)):
        with pytest.raises(ValueError):
            bt.SmaCrossoverStrategy(0, *windows)
    for strategy in (bt.MeanReversionStrategy(1), bt.SmaCrossoverStrategy(1, 2, 5)):
        with pytest.raises(IndexError):
            run_signals(strategy, market([100]))
    with pytest.raises(AttributeError):
        native.window = 2


def test_constant_window_holds_an_existing_native_and_graph_position():
    from compare_strategies import assert_equivalent
    prices = [100] * 5 + [90] * 9
    data = market(prices)
    native = bt.MeanReversionStrategy(0, 5, 1.2, .4)
    graph = mean_reversion(window=5, entry=1.2, exit=.4)
    result = assert_equivalent(native, graph, data)
    assert run_signals(native, data) == [None] * 5 + [[1.0]] + [None] * 8
    assert len(result.fills) == 1
    assert result.final_valuation.long_market_value > 0
    assert result.risk_history[-1].nonzero_market_value_positions == 1


def test_native_sma_matches_python_graph_in_python():
    from compare_strategies import assert_equivalent
    from sma_crossover import sma_crossover
    data = market([100, 100, 100, 100, 100, 105, 110, 100, 90, 85, 100, 110])
    native = bt.SmaCrossoverStrategy(0, 2, 5)
    graph = sma_crossover(short_window=2, long_window=5)
    result = assert_equivalent(native, graph, data, commission_bps=2, slippage_bps=3,
                               allow_initial_flat_signal=True)
    assert run_signals(native, data)[:5] == [None] * 5
    assert run_signals(graph, data)[:5] == [None, None, None, None, [0.0]]
    assert result.fills
    # The native dense index selects the second column and emits complete targets.
    two_columns = market([[100, 100], [100, 102], [100, 104], [100, 106]], ids=("MSFT", "AAPL"))
    indexed = bt.SmaCrossoverStrategy(1, 1, 3)
    assert run_signals(indexed, two_columns)[2] == [0.0, 1.0]


def test_native_backtest_result_exposes_stored_members_without_replay_histories():
    graph = bt.GraphBuilder()
    graph.set_output({"AAPL": graph.constant(2)}, target_kind=bt.TargetKind.QUANTITIES)
    data = market([100, 110, 120])
    result = bt.BacktestEngine().run(bt.GraphStrategy(graph.compile_plan(universe_for(data))), universe_for(data), data, bt.ExecutionModel(1))
    assert isinstance(result, bt.BacktestResult)
    assert result.num_bars == 3
    assert result.dates == ["2024-01-01", "2024-01-02", "2024-01-03"]
    assert len(result.equity_curve) == len(result.risk_history) == len(result.trading_activity_history) == 3
    assert isinstance(result.execution_log, bt.ExecutionLog)
    assert result.execution_log.size == len(result.execution_log) == len(result.fills) == 1
    assert not result.execution_log.empty
    fill = result.execution_log.at(0)
    assert (fill.order_id, fill.instrument, fill.bar_index, fill.date) == (1, 0, 1, "2024-01-02")
    assert (fill.quantity, fill.abs_quantity, fill.price, fill.side) == (2., 2., 110., bt.OrderSide.BUY)
    assert fill.fee == pytest.approx(.022)
    assert result.final_valuation.cash == pytest.approx(99779.978)
    assert result.final_valuation.position_market_value == 240
    assert result.final_valuation.realized_pnl == 0
    assert result.final_valuation.unrealized_pnl == 20
    assert result.final_valuation.account_event_pnl == 0
    assert result.final_valuation.equity == result.equity_curve[-1]
    assert result.metrics.num_bars == result.num_bars
    assert result.rejections == [] and result.num_rejections == 0
    assert isinstance(result.account_event_log, bt.AccountEventLog)
    assert result.account_event_log.events == [] and len(result.account_event_log) == 0
    flat, held = result.risk_history[:2]
    assert isinstance(held, bt.PortfolioRisk)
    assert flat.largest_position_share is None and flat.herfindahl_index is None
    assert held.nonzero_market_value_positions == 1
    assert held.long_exposure == held.net_exposure == held.gross_exposure == 220
    assert held.short_exposure == 0 and held.largest_position_share == held.herfindahl_index == 1
    assert held.gross_leverage == held.net_exposure_ratio == pytest.approx(220 / result.equity_curve[1])
    before, traded = result.trading_activity_history[:2]
    assert isinstance(traded, bt.TradingActivitySnapshot)
    assert before.gross_traded_notional == 0
    assert traded.buy_notional == traded.gross_traded_notional == 220
    assert traded.sell_notional == 0 and traded.turnover == pytest.approx(220 / 100000)
    for old_history in ("position_history", "cash_history", "realized_pnl_history", "unrealized_pnl_history"):
        assert not hasattr(result, old_history)
    with pytest.raises(AttributeError):
        result.final_valuation.cash = 0
    with pytest.raises(AttributeError):
        held.gross_exposure = 0
    with pytest.raises(IndexError):
        result.execution_log.at(99)
    copied_fills = result.fills
    copied_fills.clear()
    assert len(result.fills) == 1
    # reference_internal retains the result even when only nested objects live.
    log, events, valuation, metrics = result.execution_log, result.account_event_log, result.final_valuation, result.metrics
    del result
    gc.collect()
    assert log.at(0).quantity == fill.quantity == 2
    assert len(events) == 0 and valuation.unrealized_pnl == 20 and metrics.num_bars == 3


def test_native_result_rejections_expose_all_fields_and_reason():
    graph = bt.GraphBuilder()
    graph.set_output({"AAPL": graph.constant(-2)}, target_kind=bt.TargetKind.QUANTITIES)
    data = market([100, 110])
    engine = bt.BacktestEngine(bt.BacktestConfig(trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY))
    result = engine.run(bt.GraphStrategy(graph.compile_plan(universe_for(data))), universe_for(data), data)
    assert result.execution_log.empty and result.fills == []
    assert len(result.rejections) == result.num_rejections == 1
    rejection = result.rejections[0]
    assert isinstance(rejection, bt.OrderRejection)
    assert (rejection.order_id, rejection.instrument, rejection.bar_index, rejection.date) == (1, 0, 1, "2024-01-02")
    assert rejection.reason == bt.OrderRejectionReason.SHORT_SELLING_NOT_ALLOWED
    assert result.final_valuation.cash == result.final_valuation.equity == 100000


def test_engine_configuration_validation_and_owned_snapshot():
    config = bt.BacktestConfig(initial_cash=12345, bars_per_year=365,
                               financing=bt.FinancingConfig(cash_interest_rate=.01))
    engine = bt.BacktestEngine(config)
    config.initial_cash = 1
    config.financing.cash_interest_rate = .5
    snapshot = engine.config
    snapshot.initial_cash = -100
    snapshot.financing.cash_interest_rate = .9
    assert engine.config.initial_cash == 12345
    assert engine.config.bars_per_year == 365
    assert engine.config.financing.cash_interest_rate == .01
    for kwargs in ({"initial_cash": 0}, {"initial_cash": math.nan}, {"bars_per_year": 0},
                   {"financing": bt.FinancingConfig(borrowing_rate=-1)}):
        with pytest.raises(ValueError):
            bt.BacktestEngine(bt.BacktestConfig(**kwargs))
    assert bt.ExecutionModel(1, 2).commission_bps == 1
    assert bt.ExecutionModel(1, 2).slippage_bps == 2
    with pytest.raises(ValueError):
        bt.ExecutionModel(commission_bps=-1)
    with pytest.raises(ValueError):
        bt.ExecutionModel(slippage_bps=10000)


def test_engine_preserves_native_strategy_state_and_explicit_graph_instantiation():
    data = market([100, 101, 102, 103])
    registry = bt.InstrumentRegistry()
    registry.register_equity("AAPL")
    universe = bt.InstrumentUniverse(["AAPL"], registry)
    assert registry.contains("AAPL") and registry.size == universe.size == 1
    assert universe.instruments == ["AAPL"]
    del registry
    gc.collect()  # The native universe's borrowed registry remains alive.
    engine = bt.BacktestEngine()
    native = bt.SmaCrossoverStrategy(0, 1, 2)
    first = engine.run(native, universe, data)
    assert first.fills
    # SMA now reads the engine's actual positions/orders. Each fresh account
    # must enter independently, even when the policy object itself is reused.
    second = engine.run(native, universe, data)
    assert second.fills
    fresh = engine.run(native.fresh_instance(), universe, data)
    from compare_strategies import assert_results_equal
    assert_results_equal(first, second)
    assert_results_equal(first, fresh)

    graph = bt.GraphBuilder()
    parameter = graph.parameter("weight", default=0.0)
    compiled = plan(graph, parameter)
    instance = bt.GraphStrategy(compiled, overrides={"weight": .5})
    del compiled
    gc.collect()
    assert engine.run(instance, universe, data).fills
    assert engine.run(instance, universe, data).fills == []
    graph.set_output({"AAPL": parameter.sma(2)})
    stateful = bt.GraphStrategy(graph.compile_plan(universe), overrides={"weight": .5})
    assert engine.run(stateful, universe, data).fills
    with pytest.raises(ValueError, match="consecutive"):
        engine.run(stateful, universe, data)
    assert not hasattr(native, "run")
    assert not hasattr(bt.MeanReversionStrategy(), "run")
    assert not hasattr(instance, "run")
    compiled = graph.compile_plan(universe)
    assert not hasattr(compiled, "run")
    assert_results_equal(engine.run(compiled, universe, data), engine.run(compiled, universe, data))
    wrong_registry = bt.InstrumentRegistry(["MSFT"])
    wrong_universe = bt.InstrumentUniverse(["MSFT"], wrong_registry)
    with pytest.raises(ValueError):
        engine.run(bt.SmaCrossoverStrategy(0, 1, 2), wrong_universe, data)


def test_engine_exposes_native_financing_and_account_events():
    graph = bt.GraphBuilder()
    compiled = plan(graph, graph.constant(0.0))
    data = market([100, 100, 100])
    universe = universe_for(data)
    config = bt.BacktestConfig(initial_cash=1000,
                               financing=bt.FinancingConfig(cash_interest_rate=.365))
    result = bt.BacktestEngine(config).run(bt.GraphStrategy(compiled), universe, data)
    events = result.account_event_log.events
    assert len(events) == 2
    assert all(event.type == bt.AccountEventType.CASH_INTEREST and event.instrument is None for event in events)
    assert [event.bar_index for event in events] == [1, 2]
    assert [event.amount for event in events] == pytest.approx([1., 1.001])
    assert result.final_valuation.cash == pytest.approx(1002.001)
    assert result.final_valuation.account_event_pnl == pytest.approx(2.001)

    graph.set_output({"AAPL": graph.constant(2)}, target_kind=bt.TargetKind.QUANTITIES)
    compiled = graph.compile_plan(universe)
    payment = bt.DividendPayment(0, "2024-01-03", 2.0)
    config.financing = bt.FinancingConfig(dividends=[payment])
    engine = bt.BacktestEngine(config)
    payment.amount_per_unit = 99  # Config and engine own independent copies.
    result = engine.run(bt.GraphStrategy(compiled), universe, data)
    event, = result.account_event_log.events
    assert (event.type, event.instrument, event.bar_index, event.date, event.amount) == (
        bt.AccountEventType.DIVIDEND, 0, 2, "2024-01-03", 4.)
    assert result.final_valuation.account_event_pnl == 4
    assert result.final_valuation.equity == 1004
    invalid = bt.BacktestConfig(financing=bt.FinancingConfig(
        dividends=[bt.DividendPayment(0, "2024-02-01", 1)]))
    with pytest.raises(ValueError):
        bt.BacktestEngine(invalid).run(bt.GraphStrategy(compiled), universe, data)
