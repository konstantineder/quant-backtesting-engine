"""Shared, serial workloads for timing, memory measurement and profiling."""
import csv
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
import backtesting as bt

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from compare_strategies import assert_results_equal
from python_strategies import PythonMeanReversionStrategy, PythonSmaCrossoverStrategy


@dataclass(frozen=True)
class Scenario:
    strategy: str
    bars: int
    instruments: int
    window: int = 20

    @property
    def name(self):
        return f"{self.strategy}-{self.bars}bars-{self.instruments}assets-w{self.window}"


def load_snapshot(directory, instruments, bars):
    """Verify provider hashes and exact date alignment before constructing C++ data."""
    manifest = json.loads((directory / "manifest.json").read_text())
    datasets = manifest["datasets"][:instruments]
    if len(datasets) != instruments:
        raise ValueError(f"Snapshot contains fewer than {instruments} instruments")
    columns, metadata, dates = [], [], None
    for entry in datasets:
        path = directory / entry["file"]
        if hashlib.sha256(path.read_bytes()).hexdigest() != entry["sha256"]:
            raise ValueError(f"Snapshot checksum mismatch: {path}")
        with path.open() as stream:
            rows = list(csv.DictReader(stream))
        if (len(rows) != entry["rows"] or rows[0]["Date"] != entry["first"]
                or rows[-1]["Date"] != entry["last"]):
            raise ValueError(f"Snapshot metadata mismatch: {path}")
        if len(rows) < bars:
            raise ValueError(f"Requested {bars} bars, but {path} only contains {len(rows)}")
        rows = rows[:bars]
        current_dates = [row["Date"] for row in rows]
        if dates is not None and current_dates != dates:
            raise ValueError("Snapshot instrument dates are not aligned")
        dates = current_dates
        columns.append({field: [float(row[field]) for row in rows]
                        for field in ("Open", "High", "Low", "Close", "Volume")})
        metadata.append(entry)
    ids = [entry["ticker"] for entry in datasets]
    arrays = {field.lower(): np.asarray([column[field] for column in columns]).T
              for field in ("Open", "High", "Low", "Close", "Volume")}
    return bt.HistoricalMarketData(dates, ids, **arrays), metadata


class Workload:
    """Trade the first instrument; other slots measure valuation/context scaling.

    Shared inputs and the immutable plan are created once. Every run creates a
    fresh policy. No alternative accounting or simulation loop is implemented.
    """
    def __init__(self, scenario, data):
        self.scenario = scenario
        self.data = data
        self.registry = bt.InstrumentRegistry(data.instruments)
        self.universe = bt.InstrumentUniverse(data.instruments, self.registry)
        self.engine = bt.BacktestEngine(bt.BacktestConfig())
        self.execution = bt.ExecutionModel(commission_bps=1., slippage_bps=2.)
        self.plan = self.compile_plan()

    def compile_plan(self):
        graph = bt.GraphBuilder()
        price = graph.close(self.data.instruments[0])
        window = self.scenario.window
        guard = None
        if self.scenario.strategy == "mean":
            deviation = price.rolling_std(window)
            usable = deviation > 0.
            z = (price - price.sma(window)) / bt.where(usable, deviation, 1.)
            buy, sell = z < -2., z > 2.
            flatten = (z >= -.5) & (z <= .5)
            target = bt.where(buy, 1., bt.where(sell, -1., 0.))
            guard = usable & (buy | sell | flatten)
        else:
            target = bt.where(price.sma(5) > price.sma(window), 1., 0.)
        targets = {instrument: graph.constant(0.) for instrument in self.data.instruments[1:]}
        targets[self.data.instruments[0]] = target
        graph.set_output(targets, emit_when=guard)
        return graph.compile_plan(self.universe)

    def construct_strategy(self, backend):
        if backend == "graph":
            return bt.GraphStrategy(self.plan)
        window = self.scenario.window
        if self.scenario.strategy == "mean":
            factory = bt.MeanReversionStrategy if backend == "native" else PythonMeanReversionStrategy
            return factory(0, window, 2., .5)
        factory = bt.SmaCrossoverStrategy if backend == "native" else PythonSmaCrossoverStrategy
        return factory(0, 5, window)

    def run(self, backend):
        return self.engine.run(self.construct_strategy(backend), self.universe, self.data, self.execution)

    def validate(self):
        native = self.run("native")
        assert_results_equal(native, self.run("python"))
        assert_results_equal(native, self.run("graph"),
                             allow_initial_flat_signal=(self.scenario.strategy == "sma"))
        return {"final_equity": native.equity_curve[-1], "fills": len(native.fills),
                "rejections": len(native.rejections)}
