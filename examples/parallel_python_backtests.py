"""Spawn-safe Python callback batches. Launch this as a script, with a main guard."""
from pathlib import Path

from backtesting.batch import (
    BacktestStatus, BatchConfig, MarketDataSpec, ProcessBatchRunner,
    PythonBacktestJob, PythonStrategySpec,
)


def main():
    data = MarketDataSpec({"MSFT": str(Path(__file__).resolve().parent / "data/MSFT.csv")})
    windows = list(range(0,495,1))
    jobs = [
        PythonBacktestJob(
            f"python-mean-{window}",
            PythonStrategySpec(
                "python_strategies", 
                "PythonMeanReversionStrategy", 
                {"window": window}
            ),
            data, 
            parameters={"window": window}, 
            execution_config={"commission_bps": 1., "slippage_bps": 2.},
        ) for window in windows
    ]
    runner = ProcessBatchRunner()
    results = runner.run(jobs, BatchConfig(max_workers=8), max_pending=8)
    for result in results:
        if result.status == BacktestStatus.SUCCESS:
            print(f"{result.candidate_id}: total return={result.metrics.total_return:.2%}")
        else:
            print(f"{result.candidate_id}: {result.error.phase.name}: {result.error.message}")
    print(runner.last_run_diagnostics)


if __name__ == "__main__":
    main()
