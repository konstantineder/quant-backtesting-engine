"""Export selected OHLC/signals, equity, drawdown and performance panels."""
import argparse
from pathlib import Path

import backtesting as bt
from backtesting import plotting
from compare_strategies import load_csv


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", type=Path, default=Path(__file__).resolve().parents[1] / "benchmarks/data/MSFT.csv")
    parser.add_argument("--instrument", default="MSFT")
    parser.add_argument("--output", type=Path, default=Path("backtest-overview.svg"))
    parser.add_argument("--panels", nargs="+", choices=("prices", "equity", "drawdown", "performance"),
                        default=["prices", "equity", "performance"])
    comparison = parser.add_mutually_exclusive_group()
    comparison.add_argument("--benchmark", action="store_true", help="Add Buy & Hold equity curve")
    comparison.add_argument("--no-benchmark", action="store_true", help="Also omit Buy & Hold from the performance table")
    parser.add_argument("--hide-signals", action="store_true")
    args = parser.parse_args()
    data = load_csv(args.csv, args.instrument)
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100000.0))
    strategy = bt.MeanReversionStrategy(0, window=20)
    execution = bt.ExecutionModel(1, 2)
    result = engine.run(strategy, universe, data, execution)
    needs_benchmark = not args.no_benchmark and (args.benchmark or "performance" in args.panels)
    benchmark = None if not needs_benchmark else plotting.buy_and_hold(
        data, config=engine.config, execution_model=execution)
    figure = plotting.overview(result, data=data, benchmark=benchmark, panels=args.panels,
                               show_signals=not args.hide_signals, show_benchmark=args.benchmark,
                               title=f"{args.instrument}: mean reversion (20)")
    figure.savefig(args.output, dpi=150)
    print(args.output)


if __name__ == "__main__":
    main()
