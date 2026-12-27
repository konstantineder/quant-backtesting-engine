"""Run independent native parameter candidates; each returns a metrics summary."""
from pathlib import Path
import backtesting as bt
from backtesting.batch import BatchConfig, BacktestStatus, MeanReversionJob, NativeBatchRunner
from compare_strategies import load_csv


def main():
    data = load_csv(Path(__file__).resolve().parent / "data/MSFT.csv", "MSFT")
    universe = bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))
    windows = list(range(2,490,1))
    jobs = [MeanReversionJob(f"mean-{window}", window=window,
                            execution_model=bt.ExecutionModel(1., 2.)) for window in windows]
    results = NativeBatchRunner().run(jobs, universe, data, BatchConfig(max_workers=4))
    for result in results:
        if result.status == BacktestStatus.SUCCESS:
            print(f"{result.candidate_id}: total return={result.metrics.total_return:.2%}")
        else:
            print(f"{result.candidate_id}: {result.error.phase.name}: {result.error.message}")


if __name__ == "__main__":
    main()
