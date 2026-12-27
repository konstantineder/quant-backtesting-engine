# Python-strategy holdout optimization

The existing Optimizer now supports PythonBacktestJob factories through the
process backend. The optimizer API and native C++ engine are unchanged.

```python
from backtesting.batch import (
    MarketDataSpec, PythonBacktestJob, PythonStrategySpec, BatchConfig,
)
from backtesting.optimization import (
    GridSearch, GridSearchConfig, ParameterGrid, Optimizer, TrainTestEvaluator,
    TrainTestConfig, ObjectiveConfig, OptimizationDirection,
)

source = MarketDataSpec({"MSFT": "/absolute/path/MSFT.csv"})

def make_job(candidate_id, parameters):
    return PythonBacktestJob(
        candidate_id,
        PythonStrategySpec("python_strategies", "PythonSmaCrossoverStrategy", {
            "short_window": parameters["short_window"],
            "long_window": parameters["long_window"],
        }),
        source,
        execution_config={"commission_bps": 1., "slippage_bps": 2.},
    )

if __name__ == "__main__":
    # data/universe must describe the same ordered OHLCV data as source.
    optimizer = Optimizer(
        algorithm=GridSearch(GridSearchConfig(
            ParameterGrid({"short_window": [5, 10], "long_window": [20, 50]}),
            make_job,
        )),
        evaluator=TrainTestEvaluator(
            objective=ObjectiveConfig("sharpe_ratio", OptimizationDirection.MAXIMIZE),
            split=TrainTestConfig(0.8),
        ),
    )
    result = optimizer.run(universe=universe, data=data,
                           batch_config=BatchConfig(max_workers=4))
    print(result.selected_parameters, result.test_result)
```

AUTO chooses the process backend for Python jobs; explicit PROCESS works too.
NATIVE rejects Python jobs. Mixed native/Python candidate batches remain unsupported.
Strategy factories must be importable in spawned workers; the parent-side job
factory itself is not sent to workers. The usual main guard is required.

The optimizer derives windowed copies of job descriptions without mutating the
original jobs/spec. Selection workers retain only [0, split) market data; final-test
workers retain only [split, end). Strategy history and local bar indices refer to
that retained slice. Fresh workers/strategy/account state provide the same cold-start
policy as native holdout runs. No training positions or pending orders carry over.

MarketDataSpec adds start_bar (default 0) and stop_bar (default None). Unbounded
payloads retain version 1. Bounded descriptions use version 2; both versions are
readable, with strict field and boundary validation. Bounds are half-open and
apply to the aligned full CSV dataset. Worker initialization loads CSVs once and
slices before exposing data to callbacks. No native arrays enter the process queue.

Optimizer factories must describe the full source; stage-specific bounds are added
by orchestration. Before each stage, the parent loads the CSV source and compares
dates, instrument order and every OHLCV value with the reference data passed to
Optimizer.run. A mismatch fails before workers start. This deliberate extra parent
read avoids silently splitting one dataset while evaluating another. Files must
remain unchanged throughout a run; this is not a file-locking/snapshot service.

OptimizationResult.test_result now accepts a native CandidateResult or a
ProcessCandidateResult. Ranking, reporting and plots already support both metric
representations. Existing worker failure/cleanup and no-winner behavior are reused.
