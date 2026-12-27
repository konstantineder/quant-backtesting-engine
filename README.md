# Quantitative Backtesting Engine

A C++20 backtesting engine with a typed Python API. Native strategies, compiled strategy graphs and Python callbacks share the same execution, accounting and analytics.

## Capabilities

- **Strategies:** native C++, an expression DSL in C++/Python, or Python objects implementing `on_bar(context)`.
- **Execution:** next-bar-open market orders, target weights or quantities, slippage, commissions and cash-only constraints. C++ liquidity policies also support partial fills.
- **Accounting:** long/short positions, reversals, realized/unrealized P&L, financing, dividends and event logs.
- **Analytics:** equity, returns, drawdown, volatility, Sharpe, exposure, concentration and turnover.
- **Indicators:** incremental and batch calculations, including Lag, SMA and rolling standard deviation.
- **Parallel batches:** native/graph jobs on C++ workers; Python strategies in separate spawned processes.
- **Python tooling:** type hints, autocomplete and optional Matplotlib reports with Buy & Hold comparisons.

## Installation

Requires Python 3.10+, a C++20 compiler and CMake 3.20+. The development environment uses Python 3.13. Initial builds download C++ dependencies.

```bash
python3.13 -m venv .venv-qbe
source .venv-qbe/bin/activate
python -m pip install -e ".[plot,dev]"
```

After C++ or binding changes, rebuild with `python -m pip install --no-deps -e .` and restart Python. Pure Python edits need no rebuild with an editable installation.

## Quick start

OHLCV arrays use shape `(dates, instruments)`; one-dimensional arrays work for a single instrument. Dates must increase strictly, and instrument order must match the universe.

```python
import numpy as np
import backtesting as bt

prices = np.array([100., 102., 99., 103., 101., 105.])
data = bt.HistoricalMarketData(
    [f"2024-01-{day:02d}" for day in range(1, 7)],
    ["MSFT"], prices, prices, prices, prices, np.ones(6),
)
registry = bt.InstrumentRegistry(data.instruments)
universe = bt.InstrumentUniverse(data.instruments, registry)
engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100_000.0))
execution = bt.ExecutionModel(commission_bps=1.0, slippage_bps=2.0)

builder = bt.GraphBuilder()
price = builder.close("MSFT")
builder.set_output({"MSFT": bt.where(price < price.sma(3), 0.5, 0.0)})
plan = builder.compile_plan(universe)
result = engine.run(plan, universe, data, execution)
print(result.final_valuation.equity)
```

The same engine accepts native strategies or ordinary Python objects:

```python
native = bt.SmaCrossoverStrategy(0, short_window=2, long_window=3)

class MeanReversion:
    def on_bar(self, context: bt.StrategyContext) -> bt.TargetWeights | None:
        if context.bar_index < 2:
            return None
        prices = context.close_history(0, window=3)
        return bt.TargetWeights([0.5 if prices[-1] < prices.mean() else 0.0])

result = engine.run(MeanReversion(), universe, data, execution)
```

`None` means HOLD; an all-zero target requests FLATTEN. Targets cover the full universe in its defined order. Quantities describe desired holdings, rather than order deltas. Use fresh strategy instances for independent runs; passing an immutable compiled plan creates fresh runtime state automatically.

The strategy context provides completed bars, bounded price history, cash, equity, positions and pending quantities. Native and graph runs release the GIL; Python callbacks acquire it. Results expose metrics and histories directly from the native engine.

## Reports

![MSFT prices and signals, equity history and Buy & Hold performance comparison](docs/images/backtest-overview.svg)

Example: MSFT mean reversion on daily Yahoo Finance data from 2016 through 2025.

```python
from backtesting import plotting

benchmark = plotting.buy_and_hold(
    data, config=engine.config, execution_model=execution,
)
figure = plotting.overview(
    result, data=data, benchmark=benchmark,
    panels=("prices", "equity", "performance"),
    show_benchmark=True,
)
figure.savefig("backtest.svg")
```

Choose `prices`, `equity`, `drawdown` and `performance` panels in any order. Price charts mark long/short target signals at the decision bar; flat signals are hidden. The Buy & Hold equity curve is optional. Reports support SVG and PNG output.

The performance table compares total return, CAGR, drawdown, volatility, Sharpe, final equity, fees, fills and rejections. Buy & Hold uses the same engine, costs and constraints, with entry at the next open and no rebalancing.

## Parallel backtests

`BatchRunner` automatically selects native workers or Python processes:

```python
from backtesting.batch import BatchConfig, MeanReversionJob, BatchRunner

jobs = [MeanReversionJob(f"mean-{w}", window=w) for w in (10, 20, 50)]
results = BatchRunner().run(
    jobs, universe=universe, data=data, config=BatchConfig(max_workers=4),
)
```

Each native batch uses one concrete job type. For Python callbacks, pass `PythonBacktestJob` descriptions to the same runner, omitting `universe` and `data`. Factories must be importable. Spawned workers load a shared CSV dataset once per worker and create a fresh strategy for each candidate.

Both backends return ordered candidate summaries containing identity, parameters, status and metrics or errors. Full backtest histories are not transported by the process backend. Fresh process pools can be slower than serial execution for small batches.


## Parameter grids

`backtesting.optimization.ParameterGrid` generates ordered parameter combinations
and filters them with user-defined constraints. Grid iteration is lazy; selecting
valid combinations materializes the accepted set.
`GridSearchConfig` groups the grid, constraints and candidate factory; `GridSearch.run()`
executes accepted combinations through the existing batch runner.

Completed results provide `result.rank(...)`, `result.to_records(...)`,
`result.to_csv(...)` and `result.plot(...)` directly. Optional plots show parameter
curves and heatmaps without rerunning backtests..

## Execution model

Each bar applies financing, executes eligible orders at the open, settles fills, values the portfolio at the close and requests a strategy decision. New orders become eligible at the next bar's open.

![Strategy graph with typed inputs and conditional targets](docs/images/strategy-graph.svg)

![Compilation, graph evaluation and next-bar execution](docs/images/graph-evaluation.svg)

Compilation checks types and resolves instrument indices. Immutable plans are separate from per-run parameters, rolling buffers and emission state. Evaluation is eager: unavailable inputs propagate validity, and numerical errors raise exceptions.

Further details: [graph architecture](docs/architecture/stateful-time-series.md) and [indicator architecture](docs/architecture/indicators.md).

## Development and validation

### VS Code Dev Container

1. Select **Dev Containers: Rebuild and Reopen in Container**.
2. Select the container GCC kit, choose **Debug** or **Release**, then configure CMake.
3. Choose **Python example – C++ debugging** or **Python example – Python debugging** and press F5.

These launch configurations build the engine, tests and Python bindings together. Python uses the CMake-built package; do not install an editable package in the dev container. The standard Run/Debug File buttons do not build first, so use **CMake: Build** after source changes. Simultaneous Python and C++ breakpoints require both debuggers to attach.

### Tests and C++ builds

```bash
python -m pytest -q
python -m mypy

# Standalone C++ build and tests
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_PYTHON_BINDINGS=OFF -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Tests cover execution timing, accounting, costs, financing, constraints, graph state, Python lifetimes and strategy equivalence. Benchmarks use frozen MSFT, AAPL and SPY daily data: 2,514 bars per instrument from 2016 through 2025. Performance measurements require Release builds and describe their specific workload and environment.

### Docker reports

```bash
docker buildx build --platform linux/amd64 --load -t quant-backtesting-engine:dev .
mkdir -p outputs
docker run --rm --platform linux/amd64 --network none \
  --user "$(id -u):$(id -g)" \
  --mount type=bind,src="$(pwd)/outputs",dst=/output \
  quant-backtesting-engine:dev
```

The image includes frozen MSFT data and generates `outputs/backtest-overview.svg` offline. Append `--benchmark --output /output/comparison.svg` to include a Buy & Hold curve. The runtime contains the installed package without build tools.

## Scope and limitations

- Python execution supports equities, fixed-bps slippage, proportional commissions and unrestricted/cash-only admission. Defaults use zero costs and financing, with unlimited liquidity.
- Cash-only mode assumes immediate settlement, without broker margin or pending-order cash reservation. Pair-trading legs are admitted separately.
- Input series must be aligned. Exchange connectivity, a complete options lifecycle and futures settlement are unsupported.
- Sharpe uses a zero risk-free rate and configured `bars_per_year`. Return metrics require strictly positive equity.
