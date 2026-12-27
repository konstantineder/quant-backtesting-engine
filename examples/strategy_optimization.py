"""Optimize native SMA crossover windows and export selection and held-out test reports.

Run from the repository root with the installed package or the dev-container
CMake package on PYTHONPATH. No downloads are needed for the default MSFT data.
"""
from __future__ import annotations

import argparse
from collections.abc import Mapping
import hashlib
from pathlib import Path

import backtesting as bt
from backtesting.batch import BatchConfig, SmaCrossoverJob
from backtesting.optimization import (
    GridSearch, GridSearchConfig, ObjectiveConfig, OptimizationDirection, Optimizer, TrainTestEvaluator, TrainTestConfig,
    ParameterGrid, ParameterValue,
)
from compare_strategies import load_csv


def positive_int(value: str) -> int:
    number = int(value)
    if number <= 0:
        raise argparse.ArgumentTypeError("Must be a positive integer")
    return number


def window(parameters: Mapping[str, ParameterValue], name: str) -> int:
    value = parameters[name]
    if type(value) is not int:
        raise TypeError(f"{name} must be int")
    return value


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", type=Path, default=Path(__file__).resolve().parent / "data/MSFT.csv")
    parser.add_argument("--instrument", default="MSFT")
    parser.add_argument("--short-windows", nargs="+", type=positive_int, default=list(range(5,50,1)))
    parser.add_argument("--long-windows", nargs="+", type=positive_int, default=list(range(5,200,1)))
    parser.add_argument("--workers", type=positive_int, default=8)
    parser.add_argument("--train-fraction", type=float, default=0.8)
    parser.add_argument("--top", type=positive_int, default=5)
    parser.add_argument("--output-dir", type=Path, default=Path("outputs/sma-optimization"))
    parser.add_argument("--format", choices=("svg", "png"), default="svg")
    parser.add_argument("--no-plots", action="store_true", help="Export CSV and Markdown without Matplotlib")
    args = parser.parse_args()
    if len(set(args.short_windows)) != len(args.short_windows) or len(set(args.long_windows)) != len(args.long_windows):
        parser.error("Window lists must not contain duplicates (plot coordinates must be unique)")

    data = load_csv(args.csv, args.instrument)
    registry = bt.InstrumentRegistry(data.instruments)
    universe = bt.InstrumentUniverse(data.instruments, registry)
    config = bt.BacktestConfig(initial_cash=100_000.0)
    execution = bt.ExecutionModel(commission_bps=1.0, slippage_bps=2.0)

    def make_job(candidate_id: str, parameters: Mapping[str, ParameterValue]) -> SmaCrossoverJob:
        return SmaCrossoverJob(
            candidate_id, instrument_index=0,
            short_window=window(parameters, "short_window"),
            long_window=window(parameters, "long_window"),
            config=config, execution_model=execution,
        )

    search = GridSearch(GridSearchConfig(
        grid=ParameterGrid({
            "short_window": args.short_windows,
            "long_window": args.long_windows,
        }),
        make_job=make_job,
        constraints=[lambda p: window(p, "short_window") < window(p, "long_window")],
        candidate_prefix="sma",
    ))
    optimizer = Optimizer(algorithm=search, evaluator=TrainTestEvaluator(
        objective=ObjectiveConfig("sharpe_ratio", OptimizationDirection.MAXIMIZE),
        split=TrainTestConfig(args.train_fraction)))
    holdout = optimizer.run(universe=universe, data=data, batch_config=BatchConfig(max_workers=args.workers))
    result = holdout
    ranking = holdout.ranking
    assert ranking is not None  # Optimizer.run attaches the selection ranking.
    test_data = data.slice(holdout.split.train_stop, holdout.split.test_stop)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    optimizer.to_csv(result, args.output_dir / "candidates.csv", ranking=ranking, order="ranked")

    lines = [
        f"# {args.instrument} — SMA crossover optimization",
        "", "Parameters are selected on earlier data and frozen before evaluating the final test period.", "",
        f"- Dataset: {args.csv.resolve()} ({data.num_bars} bars)",
        f"- Selection: {data.dates[0]} to {data.dates[holdout.split.train_stop-1]} ({holdout.split.train_stop} bars)",
        f"- Test: {test_data.dates[0]} to {test_data.dates[-1]} ({test_data.num_bars} bars)",
        "- Test indicators cold-start; no training positions or orders carry over",
        f"- SHA-256: `{hashlib.sha256(args.csv.read_bytes()).hexdigest()}`",
        f"- Initial cash: {config.initial_cash:,.2f}",
        "- Costs: 1 bp commission and 2 bps slippage; next-bar-open execution",
        f"- Short windows: {args.short_windows}; long windows: {args.long_windows}",
        f"- Grid: {result.total_count}; accepted: {result.accepted_count}; skipped: {result.skipped_count}",
        f"- Ranked: {len(ranking.ranked_candidates)}; excluded: {len(ranking.excluded_candidates)}",
        "- Objective: maximize Sharpe (risk-free rate = 0)", "",
        "## Selection-period ranking", "",
        "| Candidate | Short | Long | Sharpe | Total return | CAGR | Max drawdown |",
        "|---|---:|---:|---:|---:|---:|---:|",
    ]
    for candidate in ranking.top(args.top):
        metrics = candidate.metrics
        annual = "N/A" if metrics.annual_return is None else f"{metrics.annual_return:.2%}"
        lines.append(
            f"| {candidate.candidate_id} | {candidate.parameters['short_window']} | "
            f"{candidate.parameters['long_window']} | {metrics.sharpe_ratio:.3f} | "
            f"{metrics.total_return:.2%} | {annual} | {metrics.max_drawdown:.2%} |"
        )
    lines += ["", "## Final test — frozen parameters", ""]
    if holdout.test_result is not None:
        test = holdout.test_result
        if test.metrics is not None:
            metrics = test.metrics
            annual = "N/A" if metrics.annual_return is None else f"{metrics.annual_return:.2%}"
            lines += [
                f"- Candidate: {test.candidate_id}; parameters: {holdout.selected_parameters}",
                f"- Total return: {metrics.total_return:.2%}; CAGR: {annual}",
                f"- Sharpe: {metrics.sharpe_ratio:.3f}; maximum drawdown: {metrics.max_drawdown:.2%}",
            ]
        else:
            lines += [f"- Test failed: {test.error.message}"]
    else:
        lines += ["- No eligible selection; test execution skipped."]
    console_summary = "\n".join(lines)
    best = ranking.best
    if best is None:
        lines += ["", "No eligible candidate; no plots were generated."]
    elif not args.no_plots:
        import matplotlib
        matplotlib.use("Agg")
        from matplotlib import pyplot as plt
        from backtesting import plotting

        def save(figure, name: str) -> None:
            figure.savefig(args.output_dir / f"{name}.{args.format}", dpi=150, bbox_inches="tight")
            plt.close(figure)

        save(optimizer.plot(result, x="short_window", y="long_window", metric="sharpe_ratio"), "sharpe-heatmap")
        save(optimizer.plot(result, x="short_window", y="long_window", metric="total_return"), "return-heatmap")
        save(optimizer.plot(result, x="short_window", metric="sharpe_ratio",
                         fixed={"long_window": best.parameters["long_window"]}), "short-window-curve")
        lines += ["", "## Selection-period plots", "",
                  f"![Sharpe grid](sharpe-heatmap.{args.format})", "",
                  f"![Total-return grid](return-heatmap.{args.format})", "",
                  f"![Short-window sensitivity](short-window-curve.{args.format})"]
        if holdout.test_result is not None and holdout.test_result.metrics is not None:
            # Rerun the frozen winner on test data only to obtain plotting histories.
            short = window(best.parameters, "short_window")
            long = window(best.parameters, "long_window")
            engine = bt.BacktestEngine(config)
            winner = engine.run(bt.SmaCrossoverStrategy(0, short, long), universe, test_data, execution)
            benchmark = plotting.buy_and_hold(test_data, config=config, execution_model=execution)
            save(plotting.overview(
                winner, data=test_data, benchmark=benchmark, show_benchmark=True,
                panels=("prices", "equity", "drawdown", "performance"),
                title=f"{args.instrument}: frozen SMA ({short}, {long}) — out-of-sample",
            ), "selected-backtest")
            lines += ["", "## Final test plot", "",
                      f"![Frozen strategy and Buy & Hold on test data](selected-backtest.{args.format})", "",
                      "The frozen strategy is rerun only on test data for full histories; "
                      "Buy & Hold uses the same test period, costs and starting cash."]
    if ranking.excluded_candidates:
        lines += ["", "## Excluded candidates", ""]
        lines += [f"- {candidate.candidate_id}: {candidate.reason.value}" for candidate in ranking.excluded_candidates]
    (args.output_dir / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(console_summary)
    if best is None:
        print("\nNo eligible candidate; no plots were generated.")
    print(f"\nReports saved to: {args.output_dir.resolve()}")


if __name__ == "__main__":
    main()
