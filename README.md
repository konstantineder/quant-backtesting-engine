# Quantitative Backtesting Engine

A C++20 backtesting engine with a typed Python API. Native C++ strategies, compiled strategy graphs, and Python callbacks share the same execution, accounting, and reporting engine.

## Features

- **Strategies:** C++20 policy interfaces, a C++/Python expression DSL, and ordinary Python objects with `on_bar(context)`.
- **Portfolio targets:** weights or absolute quantities, reconciled against positions and pending orders; explicit HOLD and FLATTEN behavior.
- **Execution:** next-bar-open market orders, slippage, commissions, cash-only constraints, and C++ liquidity policies supporting partial fills.
- **Accounting:** long/short positions, reversals, realized/unrealized P&L, financing charges, dividends, and event logs.
- **Analytics:** equity, drawdown, annualized volatility/Sharpe, exposure, concentration, and turnover.
- **Graphs:** typed parameters, arithmetic, comparisons, conditions, Lag, incremental SMA, and rolling standard deviation. `returns` composes existing operations.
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

The comparison covers native C++, graph, and Python implementations of mean reversion and SMA. The plot is saved at the specified path, relative to the current working directory.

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

## Python example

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

The Python context exposes completed bars and bounded history. Histories are independent NumPy copies ordered oldest to newest; `lookback=1` excludes the current bar. Saved contexts keep their original historical boundary and retain their market data. Cash and position access are not exposed in the context yet.

Native/graph evaluation releases the GIL. Python callbacks acquire it, and callback exceptions propagate to the caller. The native `BacktestResult` exposes equity, fills, rejections, financing events, final valuation, risk/activity histories, and metrics without replaying accounting in Python.

## Plotting

Install the `plot` extra, then use the native result directly:

```python
from backtesting import plotting

figure = plotting.overview(result)
figure.savefig("backtest.png", dpi=150)
```

`plotting.equity` and `plotting.drawdown` return Matplotlib Axes and accept an existing `ax`. Plot functions never call `show()`; importing the core package does not load Matplotlib.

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

See the [benchmark runner](benchmarks/run.py), [measured results](benchmarks/results/report.md), and [three-way comparison](examples/compare_strategies.py). Recorded timings describe their stated workloads and host, not a general throughput guarantee.

## Current scope

- Python execution currently exposes equities, fixed-bps slippage, proportional commissions, and unrestricted/cash-only admission. C++ execution policies additionally support volume participation limits.
- Cash-only mode assumes immediate settlement; it has no broker margin model or pending-order cash reservation. Pair legs are admitted separately.
- The backtest loop values supplied closing prices. Separate option pricing and premium-settlement components do not provide a complete options lifecycle; futures settlement is unsupported.
- Defaults are zero costs/financing and unlimited liquidity. Sharpe uses a zero risk-free rate and the configured `bars_per_year`; result metrics require strictly positive equity.
- Data adapters must align input series. Exchange connectivity and a parallel batch runner are not implemented.

Planned work includes further statistical operations, compiler deduplication, and parallel batch execution with independent worker state.
