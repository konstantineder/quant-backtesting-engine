"""Native parallel batches and spawn-process execution for Python strategies."""
from .._backtesting import (
    BacktestError, BacktestErrorPhase, BacktestStatus, BatchBackend, BatchConfig,
    CandidateResult, GraphJob, MeanReversionJob, NativeBatchRunner,
    SmaCrossoverJob, StatefulSmaCrossoverJob,
)
from .contracts import MarketDataSpec, PythonBacktestJob, PythonStrategySpec
from .process_result import MetricsSnapshot, ProcessBacktestError, ProcessCandidateResult
from .process_runner import BatchExecutionError, ProcessBatchRunner, ProcessProfileConfig

__all__ = ["MetricsSnapshot", "ProcessBacktestError", "ProcessCandidateResult", "BatchExecutionError",
           "ProcessBatchRunner", "ProcessProfileConfig", "BacktestError", "BacktestErrorPhase", "BacktestStatus", "BatchBackend", "BatchConfig",
           "CandidateResult", "GraphJob", "MeanReversionJob", "NativeBatchRunner", "SmaCrossoverJob",
           "StatefulSmaCrossoverJob", "MarketDataSpec", "PythonBacktestJob", "PythonStrategySpec"]

from .backtest_job import BatchJob
from .batch_runner import BatchRunner, BatchResults

__all__ += ["BatchJob", "BatchRunner", "BatchResults"]
