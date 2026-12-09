"""Measure standalone native policies versus Python-built compiled graphs."""
import argparse
import datetime as dt
import gc
import hashlib
import json
from pathlib import Path
import platform
import statistics
import sys
import time

import backtesting as bt
from backtesting import _backtesting

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "examples"))
from compare_strategies import assert_equivalent, load_csv
from mean_reversion import mean_reversion
from sma_crossover import sma_crossover


def measure_pair(actions, repetitions, samples):
    for action in actions.values():
        for _ in range(5):
            action()
    elapsed = {key: [] for key in actions}
    gc_was_enabled = gc.isenabled()
    gc.disable()
    try:
        for sample in range(samples):
            order = ("native", "graph") if sample % 2 == 0 else ("graph", "native")
            for key in order:
                start = time.perf_counter_ns()
                for _ in range(repetitions):
                    actions[key]()
                elapsed[key].append((time.perf_counter_ns() - start) / repetitions / 1e6)
    finally:
        if gc_was_enabled:
            gc.enable()
    return {key: {"median_ms": statistics.median(values), "min_ms": min(values),
                  "max_ms": max(values), "samples_ms": values} for key, values in elapsed.items()}


def module_build_type():
    cache = Path(_backtesting.__file__).resolve().parents[2] / "CMakeCache.txt"
    if cache.exists():
        for line in cache.read_text().splitlines():
            if line.startswith("CMAKE_BUILD_TYPE:STRING="):
                return line.partition("=")[2]
    return "unknown"


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=root / "benchmarks/data/MSFT.csv")
    parser.add_argument("--instrument", default="MSFT")
    parser.add_argument("--output", type=Path, default=root / "benchmarks/results")
    parser.add_argument("--repetitions", type=int, default=40)
    parser.add_argument("--samples", type=int, default=9)
    args = parser.parse_args()
    if args.repetitions < 1 or args.samples < 3:
        raise ValueError("Positive repetitions and at least three samples required")
    data = load_csv(args.data, args.instrument)
    costs = {"commission_bps": 1., "slippage_bps": 2.}
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    engine = bt.BacktestEngine(bt.BacktestConfig())
    execution = bt.ExecutionModel(**costs)
    cases = []
    for window in (20, 252):
        cases.append((f"Mean reversion ({window})",
                      lambda w=window: bt.MeanReversionStrategy(0, w, 2., .5),
                      lambda w=window: mean_reversion(args.instrument, w, 2., .5)))
    for short, long in ((5, 20), (50, 252)):
        cases.append((f"SMA ({short}/{long})",
                      lambda s=short, l=long: bt.SmaCrossoverStrategy(0, s, l),
                      lambda s=short, l=long: sma_crossover(args.instrument, s, l)))
    results = []
    for name, native_factory, graph_factory in cases:
        native, graph = native_factory(), graph_factory()
        assert_equivalent(native, graph, data, **costs)
        phases = {
            "construct": {"native": native_factory, "graph": graph_factory},
            "signals": {"native": lambda: native.signals(data), "graph": lambda: graph.signals(data)},
            "backtest": {"native": lambda: engine.run(native.fresh_instance(), universe, data, execution),
                         "graph": lambda: engine.run(bt.GraphStrategy(graph), universe, data, execution)},
        }
        for phase, actions in phases.items():
            measurements = measure_pair(actions, args.repetitions, args.samples)
            ratio = measurements["native"]["median_ms"] / measurements["graph"]["median_ms"]
            row = {"case": name, "phase": phase, **measurements, "native_over_graph": ratio}
            results.append(row)
            print(f"{name} / {phase}: native {measurements['native']['median_ms']:.4f} ms; "
                  f"graph {measurements['graph']['median_ms']:.4f} ms; ratio {ratio:.2f}", flush=True)
    manifest_path = root / "benchmarks/data/manifest.json"
    manifest = json.loads(manifest_path.read_text())
    digest = hashlib.sha256(args.data.read_bytes()).hexdigest()
    matched = next((entry for entry in manifest["datasets"] if entry["sha256"] == digest), None)
    report = {"recorded_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
              "system": platform.platform(), "python": sys.version, "build_type": module_build_type(),
              "extension": str(_backtesting.__file__),
              "extension_sha256": hashlib.sha256(Path(_backtesting.__file__).read_bytes()).hexdigest(),
              "instrument": args.instrument, "bars": data.num_bars, "dataset_sha256": digest,
              "execution_api": "BacktestEngine.run",
              "dataset": matched, "repetitions": args.repetitions, "samples": args.samples,
              "warmup_calls_per_path": 5, "costs": costs, "results": results}
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / "strategy_timings.json").write_text(json.dumps(report, indent=2) + "\n")
    lines = ["# Nativ versus Graph: gemessene Python-API-Laufzeiten", "",
             f"Zeitpunkt: {report['recorded_utc']}; System: {report['system']}.",
             f"Daten: {args.instrument}, {data.num_bars} tägliche Bars; SHA-256 `{digest}`.",
             f"Python-Modul ({report['build_type']}): `{report['extension']}`.", "",
             f"Median aus {args.samples} Samples mit je {args.repetitions} Aufrufen; "
             "fünf Warm-up-Aufrufe pro Pfad, alternierende Messreihenfolge, Python-GC während der Messung deaktiviert.",
             "Alle Strategiepaare wurden vorab auf exakt gleiche Signale, Fills und Accounting-Ergebnisse geprüft.", "",
             "| Strategie | Messung | Nativ, ms | Graph, ms | Nativ/Graph |",
             "|---|---|---:|---:|---:|"]
    for row in results:
        lines.append(f"| {row['case']} | {row['phase']} | {row['native']['median_ms']:.4f} | "
                     f"{row['graph']['median_ms']:.4f} | {row['native_over_graph']:.2f} |")
    lines += ["", "Ein Verhältnis Nativ/Graph über 1 bedeutet einen schnelleren Graph-Pfad.", "",
              "`construct`: nativer Konfigurationskonstruktor beziehungsweise Python-Graphbau einschließlich Kompilierung.",
              "`signals`: kompletter Signallauf ohne Engine; enthält pybind-Aufruf, frische Instanz/Runtime, Target-Vektoren und Python-Listen-Konvertierung.",
              "`backtest`: kompletter Lauf einschließlich Engine, Kosten (1 bp Commission, 2 bp Slippage), nativer BacktestResult-Erzeugung und Metriken. Kein Accounting-Replay in den Bindings.",
              "Rückgabeobjekte werden innerhalb der Zeitmessung zerstört. Zugriffe auf Ergebnislisten/-felder nach dem Backtest sind nicht enthalten.",
              "Engine, Konfiguration, Universe und ExecutionModel werden einmal vor den Backtest-Messungen erzeugt. Frische Strategieinstanzen werden innerhalb des gemessenen Aufrufs erzeugt.",
              "Datenladen und Imports liegen außerhalb aller Messungen. Graphbau/Kompilierung sind außerhalb von signals/backtest; jede Auswertung beginnt mit frischem Zustand.", "",
              "Beide Pfade rechnen während der Auswertung in C++. Native Mean-Reversion-/SMA-Policies berechnen Fenster direkt (O(window)); Graph-SMA/Std werden inkrementell fortgeschrieben. "
              "Die Messung vergleicht somit die vorhandenen Implementierungen; sie isoliert nicht ausschließlich Graph-Dispatch gegenüber einer identisch inkrementellen nativen Policy.",
              "Die kleine Zeitreihe liegt nach Warm-up im Speicher. Ergebnisse sind rechner-, Build- und strategieabhängig; keine Parallelitätsmessung.", ""]
    (args.output / "strategy_timings.md").write_text("\n".join(lines))


if __name__ == "__main__":
    main()
