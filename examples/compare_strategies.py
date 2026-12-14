"""Compare native C++, compiled graphs and Python callbacks from Python."""
import argparse
import csv
import json
import hashlib
from pathlib import Path

import numpy as np
import backtesting as bt
from mean_reversion import mean_reversion
from sma_crossover import sma_crossover
from python_strategies import PythonMeanReversionStrategy, PythonSmaCrossoverStrategy


RESULT_MEMBERS = (
    "dates", "equity_curve", "execution_log", "final_valuation", "rejections",
    "account_event_log", "risk_history", "trading_activity_history", "metrics",
    "signals", "instruments", "signals_recorded", "bars_per_year",
)
VALUATION_FIELDS = ("cash", "equity", "position_market_value", "realized_pnl", "unrealized_pnl",
                    "total_fees", "net_pnl", "account_event_pnl", "long_market_value", "short_market_value")
METRIC_FIELDS = ("total_return", "annual_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars")
FILL_FIELDS = ("order_id", "instrument", "quantity", "price", "fee", "bar_index", "date")
REJECTION_FIELDS = ("order_id", "instrument", "date", "bar_index", "reason")
EVENT_FIELDS = ("type", "amount", "date", "bar_index", "instrument")
RISK_FIELDS = ("long_exposure", "short_exposure", "gross_exposure", "net_exposure", "gross_leverage",
               "net_exposure_ratio", "nonzero_market_value_positions", "largest_position_share", "herfindahl_index")
ACTIVITY_FIELDS = ("buy_notional", "sell_notional", "gross_traded_notional", "turnover")


def record_values(record, fields):
    return tuple(getattr(record, field) for field in fields)


def assert_records_equal(left, right, fields):
    assert [record_values(value, fields) for value in left] == [record_values(value, fields) for value in right]


def assert_results_equal(native_result, graph_result, *, allow_initial_flat_signal=False):
    """Compare only members stored in the native BacktestResult; no replay."""
    assert isinstance(native_result, bt.BacktestResult)
    assert isinstance(graph_result, bt.BacktestResult)
    assert native_result.dates == graph_result.dates
    assert native_result.instruments == graph_result.instruments
    assert native_result.bars_per_year == graph_result.bars_per_year
    assert native_result.signals_recorded == graph_result.signals_recorded
    graph_signals = graph_result.signals
    if allow_initial_flat_signal and graph_signals:
        # ON_CHANGE graphs may announce an initial flat target. Account-aware
        # SMA policies hold silently while already flat. No other signal differs.
        first = graph_signals[0]
        if (first.target_kind == bt.TargetKind.WEIGHTS and all(value == 0. for value in first.targets)
                and (not native_result.signals or first.bar_index < native_result.signals[0].bar_index)):
            graph_signals = graph_signals[1:]
    assert_records_equal(native_result.signals, graph_signals, ("bar_index", "date", "target_kind", "targets"))
    np.testing.assert_array_equal(native_result.equity_curve, graph_result.equity_curve)
    assert_records_equal(native_result.execution_log.fills, graph_result.execution_log.fills, FILL_FIELDS)
    assert_records_equal(native_result.rejections, graph_result.rejections, REJECTION_FIELDS)
    assert_records_equal(native_result.account_event_log.events, graph_result.account_event_log.events, EVENT_FIELDS)
    assert_records_equal(native_result.risk_history, graph_result.risk_history, RISK_FIELDS)
    assert_records_equal(native_result.trading_activity_history, graph_result.trading_activity_history, ACTIVITY_FIELDS)
    assert record_values(native_result.final_valuation, VALUATION_FIELDS) == record_values(graph_result.final_valuation, VALUATION_FIELDS)
    assert record_values(native_result.metrics, METRIC_FIELDS) == record_values(graph_result.metrics, METRIC_FIELDS)
    assert native_result.num_bars == graph_result.num_bars


def assert_equivalent(native, graph, data, python_strategy=None, *, allow_initial_flat_signal=False, **costs):
    """Run fresh policies and compare the engine's stored results without replay."""
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig())
    execution = bt.ExecutionModel(**costs)
    native_result = engine.run(native.fresh_instance(), universe, data, execution)
    graph_result = engine.run(graph.fresh_instance(), universe, data, execution)
    assert_results_equal(native_result, graph_result, allow_initial_flat_signal=allow_initial_flat_signal)
    if python_strategy is not None:
        python_result = engine.run(python_strategy, universe, data, execution)
        assert_results_equal(native_result, python_result)
    return native_result


def load_csv(path, instrument):
    with Path(path).open() as stream:
        rows = list(csv.DictReader(stream))
    columns = {name.lower(): [float(row[name]) for row in rows] for name in ("Open", "High", "Low", "Close", "Volume")}
    return bt.HistoricalMarketData([row["Date"] for row in rows], [instrument], **columns)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", type=Path, default=Path(__file__).resolve().parents[1] / "benchmarks/data/MSFT.csv")
    parser.add_argument("--instrument", default="MSFT")
    args = parser.parse_args()
    data = load_csv(args.csv, args.instrument)
    strategies = {
        "mean_reversion": (bt.MeanReversionStrategy(0, window=20), mean_reversion(args.instrument),
                           PythonMeanReversionStrategy()),
        "sma_crossover": (bt.SmaCrossoverStrategy(0, 5, 20), sma_crossover(args.instrument),
                          PythonSmaCrossoverStrategy()),
    }
    summary = {"instrument": args.instrument, "bars": data.num_bars,
               "dataset_sha256": hashlib.sha256(args.csv.read_bytes()).hexdigest(),
               "commission_bps": 1, "slippage_bps": 2,
               "execution_api": "BacktestEngine.run",
               "variants": ["native_cpp", "graph", "python_callback"],
               "compared_result_members": RESULT_MEMBERS, "comparisons": {}}
    for name, (native, graph, python_strategy) in strategies.items():
        result = assert_equivalent(native, graph, data, python_strategy, commission_bps=1, slippage_bps=2)
        summary["comparisons"][name] = {"identical": True, "fills": len(result.fills),
                                         "final_equity": result.final_valuation.equity}
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
