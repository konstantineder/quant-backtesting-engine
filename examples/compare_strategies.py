"""Compare standalone C++ policies and Python-built graphs from Python."""
import argparse
import csv
import json
import hashlib
from pathlib import Path

import numpy as np
import backtesting as bt
from mean_reversion import mean_reversion
from sma_crossover import sma_crossover


def assert_equivalent(native, graph, data, **costs):
    """Run both policies independently and check signals and full accounting."""
    assert native.signals(data) == graph.signals(data), "Signals differ"
    native_result, graph_result = native.run(data, **costs), graph.run(data, **costs)
    for field in ("dates", "equity_curve", "position_history", "cash_history",
                  "realized_pnl_history", "unrealized_pnl_history"):
        np.testing.assert_array_equal(getattr(native_result, field), getattr(graph_result, field), err_msg=field)
    def fills(result):
        return [(f.order_id, f.instrument, f.quantity, f.price, f.fee, f.bar_index, f.date) for f in result.fills]
    assert fills(native_result) == fills(graph_result), "Fills differ"
    assert native_result.num_rejections == graph_result.num_rejections
    for field in ("cash", "equity", "position_market_value", "realized_pnl", "unrealized_pnl",
                  "total_fees", "net_pnl", "long_market_value", "short_market_value"):
        assert getattr(native_result.final_valuation, field) == getattr(graph_result.final_valuation, field), field
    for field in ("total_return", "max_drawdown", "volatility", "sharpe_ratio", "num_bars"):
        assert getattr(native_result.metrics, field) == getattr(graph_result.metrics, field), field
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
        "mean_reversion": (bt.MeanReversionStrategy(0, window=20), mean_reversion(args.instrument)),
        "sma_crossover": (bt.SmaCrossoverStrategy(0, 5, 20), sma_crossover(args.instrument)),
    }
    summary = {"instrument": args.instrument, "bars": data.num_bars,
               "dataset_sha256": hashlib.sha256(args.csv.read_bytes()).hexdigest(),
               "commission_bps": 1, "slippage_bps": 2, "comparisons": {}}
    for name, (native, graph) in strategies.items():
        result = assert_equivalent(native, graph, data, commission_bps=1, slippage_bps=2)
        summary["comparisons"][name] = {"identical": True, "fills": len(result.fills),
                                         "final_equity": result.final_valuation.equity}
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
