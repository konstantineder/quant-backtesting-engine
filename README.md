# Quantitative Backtesting Engine

A C++20 backtesting engine with a typed Python API. Native C++ strategies, compiled strategy graphs, and Python callbacks share the same execution, accounting, and reporting engine.

## Features

- **Strategies:** C++20 policy interfaces, a C++/Python expression DSL, and ordinary Python objects with `on_bar(context)`.
- **Portfolio targets:** weights or absolute quantities, reconciled against positions and pending orders; explicit HOLD and FLATTEN behavior.
- **Execution:** next-bar-open market orders, slippage, commissions, cash-only constraints, and C++ liquidity policies supporting partial fills.
- **Accounting:** long/short positions, reversals, realized/unrealized P&L, financing charges, dividends, and event logs.
- **Analytics:** equity, drawdown, annualized volatility/Sharpe, exposure, concentration, and turnover.
- **Graphs:** typed parameters, arithmetic, comparisons, conditions, Lag, incremental SMA, and rolling standard deviation. `returns` composes existing operations.
- **Indicators:** native SMA, RollingStd and Lag classes with static, batch and incremental APIs, shared by C++ strategies, graphs and Python. See [indicator architecture](docs/architecture/indicators.md).
- **Python:** pybind11 bindings, type stubs, autocomplete support, and optional equity/drawdown plots.

## Build and install

Requires a C++20 compiler and CMake 3.20+. The Python package requires Python 3.10+; the commands below use the project's Python 3.13 development environment. Initial builds download C++ dependencies through CMake.

```bash
python3.13 -m venv .venv-qbe       # Once; reuse an existing environment
source .venv-qbe/bin/activate
python -m pip install -e ".[plot,dev]"
```

Run examples from the repository root:

```bash
python examples/compare_strategies.py
python examples/plot_backtest.py --output backtest-overview.png
```

The comparison covers native C++, graph, and Python implementations of mean reversion and SMA. The plot example runs native MSFT mean reversion. The output path is relative to the current working directory.

After C++ or binding changes, rebuild and reinstall:

```bash
python -m pip install --no-deps -e .
```

Restart running Python processes or notebook kernels afterward. Pure Python edits need no rebuild with an editable installation. In VS Code, select `.venv-qbe/bin/python` as the interpreter.

For a C++-only build:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_PYTHON_BINDINGS=OFF -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

## Development in VS Code / Dev Container

Open the repository with **Dev Containers: Rebuild and Reopen in Container**.
The setup creates `.venv-container` with development dependencies and removes
the editable package installation: CMake builds the package used during development.

1. Select the container GCC kit with **CMake: Select a Kit**.
2. Select **Debug** or **Release** with **CMake: Select Variant**, then configure.
3. Open an executable Python example and select a launch configuration:
   - **Python example – C++ debugging**: F5 starts Python under GDB for C++ breakpoints.
   - **Python example – Python debugging**: F5 enables Python breakpoints.
   - **Run Without Debugging** runs the selected configuration without a debugger.

Both configurations build all CMake targets before launch. The selected variant
applies to the engine, GoogleTests and pybind11 extension together. Debugging
Python and C++ simultaneously requires attaching both debuggers to the same process.

The generated `.vscode/container.env` and launch environment point Python to
`build-container/python`. **Run Python File**, **Debug Python File**, pytest and
new Python terminals use this package too; the plain file buttons do not build it
first, so run **CMake: Build** after source changes. Restart existing terminals
after setup. Initial configuration/build requires network access for dependencies.

The workspace `.vscode` configuration targets the Linux Dev Container; use a
separate local configuration when developing directly on macOS.
Do not install the package editable inside this environment: use the CMake build.
The pip installation and root Dockerfile remain the packaging/release workflows.

## Docker

Build the Linux image from the repository root (the initial build needs network access):

```bash
docker buildx build --platform linux/amd64 --load -t quant-backtesting-engine:dev .
mkdir -p outputs
docker run --rm --platform linux/amd64 --network none \
  --user "$(id -u):$(id -g)" \
  --mount type=bind,src="$(pwd)/outputs",dst=/output \
  quant-backtesting-engine:dev
```

The report is saved to `outputs/backtest-overview.svg`. The image includes a frozen
MSFT daily dataset in `examples/data/`; running it needs no downloads. `--user`
makes the mounted output writable as your host user on Linux and macOS. Without
this override the container runs as the non-root user `runner` (UID 10001).

Run the deterministic native/Python backtest and SVG smoke test offline:

```bash
docker run --rm --platform linux/amd64 --network none \
  --user "$(id -u):$(id -g)" \
  --mount type=bind,src="$(pwd)/outputs",dst=/output \
  --entrypoint python quant-backtesting-engine:dev /app/smoke_test.py
```

Arguments after the image name replace the default report arguments, for example
`--benchmark --output /output/comparison.svg`. To use another CSV, mount its directory
and pass `--csv /path/in/container/data.csv --instrument SYMBOL --output /output/report.svg`.
The runtime contains the installed package and Linux native extension; compilers
are confined to the builder stage.

## Python example

Standalone indicators are available without constructing a graph:

```python
from backtesting.indicators import SMA, RollingStd, Lag

mean = SMA.calculate([10.0, 12.0, 14.0])       # 12.0
series = SMA.batch([10.0, 12.0, 14.0, 16.0], window=3)
indicator = RollingStd(window=20, ddof=1)
value = indicator.update(100.0)               # None during warmup
indicator.reset()                            # Keeps window and ddof
```

`StatefulSmaCrossoverStrategy` uses incremental indicators and requires consecutive
bars starting at zero; use `fresh_instance()` for an independent run.
`StatelessSmaCrossoverStrategy` calculates each window from market history.
The existing `SmaCrossoverStrategy` name remains an alias of the stateless variant.

OHLCV arrays have shape `(dates, instruments)`; one-dimensional arrays are accepted for a single instrument. Dates must be strictly increasing and instrument order must match the universe.

```python
import numpy as np
import backtesting as bt

prices = np.array([100., 102., 99., 103., 101., 105.])
dates = [f"2024-01-{day:02d}" for day in range(1, 7)]
data = bt.HistoricalMarketData(
    dates, ["MSFT"], prices, prices, prices, prices, np.ones(6)
)
registry = bt.InstrumentRegistry(data.instruments)
universe = bt.InstrumentUniverse(data.instruments, registry)
engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=100_000.0))
execution = bt.ExecutionModel(commission_bps=1.0, slippage_bps=2.0)

graph = bt.GraphBuilder()
price = graph.close("MSFT")
graph.set_output({"MSFT": bt.where(price < price.sma(3), 0.5, 0.0)})
strategy = graph.compile(universe)
result = engine.run(strategy, universe, data, execution)
print(result.final_valuation.equity)
```

`compile()` returns a stateful `GraphStrategy`; use `strategy.fresh_instance()`
for an independent run with the same parameters. For a reusable immutable plan,
use `plan = graph.compile_plan(universe)`: each `engine.run(plan, ...)` creates
fresh runtime state. Instantiate `bt.GraphStrategy(plan, overrides={...})` for
parameter overrides; `plan.evaluate(data)` exposes node values for diagnostics.

Alternatively, pass a fresh native strategy:

```python
strategy = bt.SmaCrossoverStrategy(0, short_window=2, long_window=3)
result = engine.run(strategy, universe, data, execution)
```

Or define the decision logic in Python, without inheritance or a wrapper:

```python
class MyStrategy:
    def on_bar(self, context: bt.StrategyContext) -> bt.TargetWeights | None:
        if context.bar_index < 2:
            return None
        prices = context.close_history(0, window=3)
        return bt.TargetWeights([0.5 if prices[-1] < prices.mean() else 0.0])

result = engine.run(MyStrategy(), universe, data, execution)
```

`None` means HOLD: retain positions and working orders. An all-zero target requests FLATTEN. Targets cover the complete universe in its defined order; quantities are desired holdings, not order deltas. Strategy instances retain state, so use fresh instances for independent runs.

The Python context exposes completed bars, bounded history, `cash`, `equity`, `in_position()`, `position_quantity(instrument)`, `average_entry_price(instrument)` and `pending_quantity(instrument)`. Positions reflect settled fills; pending quantities are signed remaining orders. Histories are independent NumPy copies ordered oldest to newest; `lookback=1` excludes the current bar. Saved contexts retain their market data and a fixed snapshot of that bar's portfolio. SMA and pair-trading callbacks use these positions/orders to decide whether to enter, hold or exit.

Native/graph evaluation releases the GIL. Python callbacks acquire it, and callback exceptions propagate to the caller. The native `BacktestResult` exposes equity, fills, rejections, financing events, final valuation, risk/activity histories, and metrics without replaying accounting in Python.

## Plotting

![Backtest overview with MSFT OHLC bars, signal markers, equity history and a performance comparison against Buy & Hold](docs/images/backtest-overview.svg)

Example: MSFT mean reversion on daily Yahoo Finance data from 2016 through 2025. The Buy & Hold equity curve can be enabled separately with `--benchmark`.

Install the `plot` extra and select the views you need:

```python
from backtesting import plotting

benchmark = plotting.buy_and_hold(
    data, config=engine.config, execution_model=execution
)
figure = plotting.overview(
    result, data=data, benchmark=benchmark,
    panels=("prices", "equity", "performance"),
    instruments=["MSFT"],
    show_benchmark=True,  # Optional Buy & Hold equity curve
)
figure.savefig("backtest.png", dpi=150)
```

Panels can be `prices`, `equity`, `drawdown` or `performance`, in any order. Prices show Long/Short target markers at the actual decision bar, including unfilled/rejected signals; flat markers are hidden. Omit `instruments` to chart every input instrument. The Buy & Hold equity curve is opt-in via `show_benchmark=True`; a supplied benchmark remains in the performance table independently. Existing `overview(result)` calls retain equity/drawdown panels.

Standalone `prices(result, data, instrument="MSFT")`, `equity(result, benchmark=benchmark)`, `drawdown(result)` and `performance(result, benchmark=benchmark)` return Axes and accept an existing `ax`. Figures never call `show()`; Matplotlib loads only when plotting.

The table reads native total return, annual return (CAGR), drawdown, volatility and Sharpe, plus final equity, fees, fills and rejections. CAGR uses `(last / first) ** (bars_per_year / (num_bars - 1)) - 1`; it is unavailable for fewer than two observations or unrepresentable values. Benchmark dates, initial equity and annualization frequency must match.

Buy & Hold uses the same native engine: a target on bar zero, execution at the next open, then no rebalancing. Default weights are equal across inputs; override with `weights={"MSFT": 1.0}`. Pass the strategy's config and execution model for matching costs, constraints and financing; rejected benchmark entries remain rejected. Signal recording defaults to on; disable with `BacktestConfig(record_signals=False)` and plot prices with `show_signals=False`.

```bash
python examples/plot_backtest.py --panels prices equity performance --output backtest.png
python examples/plot_backtest.py --benchmark --output backtest-with-benchmark.png
```

## Architecture and execution

Each bar applies financing, executes eligible working orders at the open, settles admitted fills, values the portfolio at the close, and asks the strategy for a target. New orders cannot fill before the next bar's open.

### Strategy graph

![Typed sources, comparison, and conditional portfolio target](docs/images/strategy-graph.svg)

### Compilation and evaluation

![Graph compilation, per-bar evaluation, and next-bar execution](docs/images/graph-evaluation.svg)

Compilation validates types and resolves instrument indices. Immutable plans are shared independently of per-run parameters, rolling buffers, and emission state. Graph evaluation is eager; unavailable inputs propagate validity, while numerical errors raise exceptions. The full lifecycle and C++ DSL are documented in the [architecture guide](docs/architecture/stateful-time-series.md).

## Validation and benchmarks

```bash
python -m pytest -q
python -m mypy
```

Tests cover execution timing, accounting, costs, financing, constraints, graph compilation/state, Python lifetimes, and strategy equivalence. Mean-reversion and SMA comparisons use frozen Yahoo Finance data for MSFT, AAPL, and SPY: 2,514 daily bars each, from 2016-01-04 to 2025-12-31.

Build and run the native benchmark inside the dev container:

```bash
cmake -S . -B build-container -DBUILD_BENCHMARKS=ON
cmake --build build-container --target time_series_benchmark --parallel 2
python benchmarks/run.py --data examples/data --output /tmp/backtesting-benchmark --batch 1
```

The runner defaults to `build-container/time_series_benchmark` on Linux and
`build-python/time_series_benchmark` on macOS. Native binaries must be built for
the current OS. For performance measurements, use a separate Release build and
select its binary with `--executable`; `--batch 1` is a quick functional check.

See the [benchmark runner](benchmarks/run.py), [measured results](benchmarks/results/report.md), and [three-way comparison](examples/compare_strategies.py). Recorded timings describe their stated workloads and host, not a general throughput guarantee.

The serial [performance baseline](benchmarks/results/par-000/serial-release-2026-12-15/report.md)
is followed by completed [job contracts](docs/PAR-001.md) and the C++
[native batch runner](docs/PAR-002.md). Run
`python benchmarks/compare_strategies.py --mode timing` for serial
native/graph/Python baselines; `--mode python`, `memory`, and `native` provide
separate profiling/memory workloads. Python [native batch bindings](docs/PAR-003.md) are available through
`backtesting.batch`; Python process execution follows in PY-001.

## Current scope

- Python execution currently exposes equities, fixed-bps slippage, proportional commissions, and unrestricted/cash-only admission. C++ execution policies additionally support volume participation limits.
- Cash-only mode assumes immediate settlement; it has no broker margin model or pending-order cash reservation. Pair legs are admitted separately.
- The backtest loop values supplied closing prices. Separate option pricing and premium-settlement components do not provide a complete options lifecycle; futures settlement is unsupported.
- Defaults are zero costs/financing and unlimited liquidity. Sharpe uses a zero risk-free rate and the configured `bars_per_year`; result metrics require strictly positive equity.
- Data adapters must align input series. Exchange connectivity and a parallel batch runner are not implemented.

Planned work includes further statistical operations, compiler deduplication, and parallel batch execution with independent worker state.


## Batch job descriptions

`backtesting.batch` provides versioned Python job descriptions for the upcoming
process backend. Creating or serializing them does not import user strategies,
load CSV data or start backtests.

```python
import json
from backtesting.batch import MarketDataSpec, PythonBacktestJob, PythonStrategySpec

job = PythonBacktestJob(
    candidate_id="mean-window-20",
    strategy=PythonStrategySpec(
        module="python_strategies",
        qualname="PythonMeanReversionStrategy",
        kwargs={"instrument_index": 0, "window": 20},
    ),
    data=MarketDataSpec({"MSFT": "examples/data/MSFT.csv"}),
    execution_config={"commission_bps": 1.0, "slippage_bps": 2.0},
)
restored = PythonBacktestJob.from_payload(json.loads(json.dumps(job.to_payload())))
```

Payloads preserve instrument order and own their nested metadata. They contain
plain finite JSON values, absolute CSV paths and complete configuration defaults.
Factory importability, data access and native domain validation are checked at
worker initialization in a later ticket. See [PAR-001](docs/PAR-001.md) for the
completed contracts and backend compatibility rules.


Native strategies and compiled graphs can run in parallel from Python:

```python
from backtesting.batch import BatchConfig, MeanReversionJob, NativeBatchRunner

jobs = [MeanReversionJob(f"mean-{window}", window=window) for window in (10, 20, 50)]
results = NativeBatchRunner().run(jobs, universe, data, BatchConfig(max_workers=4))
```

Each batch uses one concrete job type. Results contain candidate identity,
parameters, status and metrics/error summaries. See [PAR-003](docs/PAR-003.md),
[the runnable example](examples/parallel_backtests.py), and
[measurements](benchmarks/results/par-003/release/report.md).
