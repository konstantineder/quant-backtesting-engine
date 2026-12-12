"""Validate the installed native engine and SVG export inside Docker."""

import argparse
import math
from pathlib import Path
import sysconfig
import xml.etree.ElementTree as ET

import numpy as np

import backtesting as bt
import backtesting._backtesting as native
from backtesting import plotting


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


class RoundTrip:
    def on_bar(self, context):
        if context.bar_index == 0:
            return bt.TargetQuantities([2.0])
        if context.bar_index == 2:
            return bt.TargetQuantities([0.0])
        return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--output",
        type=Path,
        default=Path("/output/smoke.svg"),
    )
    args = parser.parse_args()

    suffix = sysconfig.get_config_var("EXT_SUFFIX")
    check(
        native.__file__.endswith(suffix),
        "The native extension was not loaded",
    )

    prices = np.array([100.0, 110.0, 120.0, 115.0, 118.0])
    dates = [f"2024-01-{day:02d}" for day in range(1, 6)]

    data = bt.HistoricalMarketData(
        dates,
        ["TEST"],
        prices,
        prices,
        prices,
        prices,
        np.full(5, 1000.0),
    )

    registry = bt.InstrumentRegistry(["TEST"])
    universe = bt.InstrumentUniverse(["TEST"], registry)
    engine = bt.BacktestEngine(
        bt.BacktestConfig(initial_cash=1000.0)
    )
    execution = bt.ExecutionModel()

    # Check a native C++ policy.
    native_result = engine.run(
        bt.SmaCrossoverStrategy(0, 1, 2),
        universe,
        data,
        execution,
    )
    check(native_result.num_bars == 5, "Native strategy bar count")
    check(len(native_result.fills) > 0, "Native strategy produced no fills")

    # Check deterministic next-bar execution.
    result = engine.run(
        RoundTrip(),
        universe,
        data,
        execution,
    )

    check(
        [fill.bar_index for fill in result.fills] == [1, 3],
        "Unexpected execution bars",
    )
    check(
        [fill.quantity for fill in result.fills] == [2.0, -2.0],
        "Unexpected fill quantities",
    )
    check(
        math.isclose(result.final_valuation.equity, 1010.0),
        "Unexpected final equity",
    )

    np.testing.assert_allclose(
        result.equity_curve,
        [1000.0, 1000.0, 1020.0, 1010.0, 1010.0],
    )

    figure = plotting.overview(
        result,
        data=data,
        panels=("prices", "equity", "performance"),
    )

    args.output.parent.mkdir(parents=True, exist_ok=True)
    figure.savefig(args.output)

    root = ET.parse(args.output).getroot()
    check(root.tag.endswith("svg"), "Invalid SVG export")

    print(f"Smoke test passed: {args.output}")


if __name__ == "__main__":
    main()

