"""Run the native engine and export a typed Python equity/drawdown view."""
import argparse
from pathlib import Path

import backtesting as bt
from backtesting import plotting
from compare_strategies import load_csv


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", type=Path, default=Path(__file__).resolve().parents[1] / "benchmarks/data/MSFT.csv")
    parser.add_argument("--instrument", default="MSFT")
    parser.add_argument("--output", type=Path, default=Path("backtest-overview.png"))
    args = parser.parse_args()
    data = load_csv(args.csv, args.instrument)
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100000.0))
    strategy = bt.MeanReversionStrategy(0, window=20)
    result = engine.run(strategy, universe, data, bt.ExecutionModel(1, 2))
    figure = plotting.overview(result, title=f"{args.instrument}: mean reversion (20)")
    figure.savefig(args.output, dpi=150)
    print(args.output)


if __name__ == "__main__":
    main()
