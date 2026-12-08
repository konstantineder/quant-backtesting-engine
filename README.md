# Quantitative Backtesting Engine

> A modular C++20 engine for historical strategy backtesting, portfolio accounting, execution modelling, and risk analytics.

---

## Overview

This project provides a quantitative research engine built around explicit trading semantics: strategies observe completed bars, submit portfolio targets, and trade at the next bar's open at the earliest. Execution, settlement, valuation, and reporting are separate components, making their assumptions inspectable and testable.

Native C++ strategies use concept-based interfaces. A second strategy path is under development: declarative computational graphs that compile into an owning, read-only execution plan with validated types and resolved instrument indices.

**Current status:** native and graph-based strategies run through the same backtesting interface. Graph compilation, per-bar evaluation, target generation, and emission policies are implemented. Lag, incremental SMA, and rolling standard deviation are implemented. Python strategy definitions and parallel batch execution are planned.

---

## Key Features

### Strategies & Portfolio Targets

- C++20 `StrategyPolicy` interface with compile-time dispatch.
- Complete portfolio targets expressed as weights or absolute quantities.
- Explicit distinction between HOLD (`std::nullopt`) and FLATTEN (an all-zero target).
- Order reconciliation against both current positions and pending orders.
- Native long-only SMA crossover strategy with warm-up handling and configuration-only reconstruction through `freshInstance()`.

### Execution & Trading Costs

- Next-bar-open market-order execution.
- Composable slippage, commission, and liquidity policies.
- Fixed-basis-point adverse slippage and proportional-notional commission.
- Previous-bar-volume participation limits with partial fills and persistent residual orders.
- Shared per-instrument liquidity budgets, consumed in submission order.
- Fill logs and explicit order-rejection records.

### Trading Constraints & Financing

- `UNRESTRICTED` and `CASH_ONLY` admission modes.
- Cash-only checks against post-trade cash and positions, including fees.
- Sequential admission: accepted fills update the account before the next candidate is checked.
- Cash interest, borrowing charges, equity short-borrow fees, and configured dividend payments.
- Separate account-event records for financing and dividends.

### Accounting, Valuation & Risk

- Long and short positions, partial closes, and position reversals.
- Contract multipliers and premium-style cash settlement for equities and European options.
- Realized and unrealized P&L, accumulated fees, financing P&L, cash, and equity.
- Long, short, gross, and net exposure; gross leverage and net-exposure ratios.
- Portfolio concentration: largest-position share and Herfindahl index.
- Per-bar buy, sell, and gross traded notionals, plus two-sided turnover.
- Equity curves, total return, maximum drawdown, annualized volatility, and Sharpe ratio.
- Separate pricing components, including a Black–Scholes pricer for European options.

### Declarative Strategy Graphs

- Value-based nodes represented with flat `std::variant` types.
- Stable, graph-local `NodeId` and `ParameterId` identifiers.
- Constants and typed parameter definitions (`double`, `int64_t`, and `bool`).
- Per-run parameter sets with named overrides, exact type validation, and index-based access.
- OHLCV sources, arithmetic, comparisons, logical operations, conditional expressions, and stateful Lag/SMA/RollingStd operations.
- Output metadata for target weights or quantities, optional emission conditions, and emission modes.
- Static type analysis, including numeric promotion and output validation.
- Compilation into an owning `CompiledStrategyGraph` with instrument indices and targets arranged in universe order.
- Per-bar evaluation with reusable result buffers, explicit availability, typed arithmetic, and preserved division-by-zero and overflow exceptions.
- Typed per-run historical state pools, compiled warm-up estimates, and incremental rolling statistics.
- `GraphStrategy` produces weight or quantity targets with optional emission conditions and `EVERY_BAR` / `ON_CHANGE` policies.

The builder accepts dependencies only on existing nodes, so insertion order is already topological. `GraphStrategy` satisfies the same `StrategyPolicy` concept as native strategies; each independent run uses a fresh instance with its own parameter, evaluation, and emission state.

---

## Architecture

### Native Backtesting

```text
HistoricalMarketData + InstrumentUniverse
                    |
              BacktestEngine
                    |
       +------------+-------------+
       |                          |
 StrategyPolicy             PendingOrderBook
       |                          |
 PortfolioTarget           ExecutionModel
       |                  /       |       \
 OrderGenerator      Slippage Commission Liquidity
       |                          |
       +------------------ Trading constraints
                                  |
                           Account + Event log
                                  |
                         Valuation & Analytics
                                  |
                            BacktestResult
```

Each bar follows a defined sequence:

1. Apply financing and dividend events to carried balances and positions.
2. Generate opening fill candidates for working orders.
3. Admit candidates sequentially and settle accepted fills.
4. Mark the portfolio to market at the close.
5. Ask the strategy for a portfolio target using data available through that bar.
6. Reconcile the target into cancellations and new orders for subsequent execution.
7. Record equity, risk, and trading activity.

New orders never fill on their submission bar. Slippage is included in execution prices; commission is recorded separately as a fee.

### Strategy Graph Example

![Strategy graph with typed source nodes, a comparison, and a conditional target weight](docs/images/strategy-graph.svg)

This single-instrument example compares the current AAPL close with an integer threshold parameter. `WhereNode` selects a 50% target weight when the comparison is true and a zero weight otherwise. Nodes are evaluated in ascending `NodeId` order, so every dependency is available before its user. The dashed output box is metadata mapping the final node to an instrument, rather than another computation node.

### Graph Compilation & Evaluation

![Compilation of a strategy graph and per-bar evaluation through to next-bar order execution](docs/images/graph-evaluation.svg)

Compilation validates the graph and resolves instrument mappings once. On each bar, `GraphEvaluator` computes node values using run-local parameters and reusable buffers. `GraphStrategy` applies `emit_when` and the selected emission policy, then returns HOLD or a complete portfolio target. The engine reconciles emitted targets into orders, which can fill at the next bar's open at the earliest.

Compiled plans own their data and expose read-only access. They do not depend on the lifetime of the source graph, universe, or registry. Strategy instances can share these plans while keeping evaluation state and parameter values separate.

`GraphEvaluator` retains only the immutable compiled plan. Evaluation receives an explicit `GraphRuntimeState`, which owns a `ParameterSet` and a reusable, typed result buffer:

```cpp
const GraphEvaluator evaluator{compiled_graph};
GraphRuntimeState runtime{compiled_graph}; // optional named overrides at construction
const auto values = evaluator.evaluate(context, runtime);
```

Here `compiled_graph` is a `std::shared_ptr<const CompiledStrategyGraph>`. Runtime and evaluator must use the same compiled plan object; a mismatch is rejected before evaluation. Both retain shared ownership of the plan. Different runtime instances may use the same const evaluator independently; concurrent calls must use different runtimes. The returned span refers to the supplied runtime's buffer and is overwritten on subsequent evaluations of that runtime. `GraphStrategy` owns one runtime per strategy instance, leaving the engine's strategy interface unchanged. Numerical errors continue to throw their existing exceptions. Warm-up and unavailable observations have separate validity flags and produce HOLD when required outputs are unavailable. A failed stateful evaluation invalidates results and requires a fresh runtime; stateless recovery remains supported.

---

## Stateful Time-Series Execution

```cpp
const auto previous = graph.lag(price, 1);
const auto mean = graph.sma(price, 20);
const auto volatility = graph.rollingStd(price, 20, 1); // sample std, ddof = 1
```

The builder creates generic symbolic `TimeSeriesNode` definitions. The existing compiler specializes them into direct `CompiledLagNode`, `CompiledSMANode`, and `CompiledRollingStdNode` alternatives, and records configuration in typed state layouts. Each runtime allocates its own historical buffers before evaluation. All initial time-series operations consume numeric values and produce `DOUBLE`; Lag periods must be positive.

Every node is evaluated in topological order, including stateful nodes in unselected branches and while signal emission is suppressed. Missing observations occupy bar positions; rolling statistics require a complete valid window. `Where` requires only the selected branch to be available. Static history metadata never replaces runtime validity or skips warm-up evaluation.

The first successful stateful evaluation establishes the start; subsequent bar indices must be consecutive. For a new run, construct a fresh strategy instance. Expected unavailability is separate from numerical errors, which retain their existing exceptions. The complete implementation roadmap, object lifetimes, function call sequence, numerical conventions and failure contract are documented in [TS-001.B–L: architecture and execution lifecycle](docs/architecture/stateful-time-series.md).

---

## Installation & Quick Start

### Requirements

- A compiler and standard library supporting C++20.
- CMake 3.20 or newer.
- Git and network access for the initial dependency download.

CMake fetches Eigen 3.4.0, magic_enum 0.9.8, and GoogleTest 1.17.0. The project currently builds the `trader` static library and the `portfolio_tests` executable.

### Build & Test

```bash
git clone https://github.com/konstantineder/quant-backtesting-engine.git
cd quant-backtesting-engine

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

To run only the graph compiler and compilation tests:

```bash
./build/portfolio_tests --gtest_filter='GraphCompilerTest.*:GraphCompilationTest.*:CompiledStrategyGraphTest.*'
```

### Native Strategy Example

The following program builds a small in-memory dataset and runs a native SMA strategy. Link it against the CMake target `trader`.

```cpp
#include "backtesting/backtest_engine.hpp"
#include "instrument/instrument_registry.hpp"
#include "instrument/instrument_universe.hpp"
#include "market_data/historical_market_data.hpp"
#include "strategy/sma_crossover_strategy.hpp"

#include <chrono>
#include <iostream>
#include <vector>

int main() {
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});

    OHLCVData bars;
    bars.close = MarketMatrix(6, 1);
    bars.close << 100.0, 101.0, 103.0, 102.0, 104.0, 105.0;
    bars.open = MarketMatrix(6, 1);
    bars.open << 100.0, 100.0, 101.0, 103.0, 102.0, 104.0;
    bars.high = bars.open.cwiseMax(bars.close);
    bars.low = bars.open.cwiseMin(bars.close);
    bars.volume = MarketMatrix::Constant(6, 1, 10'000.0);

    std::vector<Date> dates;
    const Date start = std::chrono::sys_days{
        std::chrono::year{2024} / 1 / 1
    };
    for (int i = 0; i < 6; ++i) {
        dates.push_back(start + std::chrono::days{i});
    }

    HistoricalMarketData data{dates, {"AAPL"}, bars};
    const auto universe = InstrumentUniverse::fromInstrumentIds(
        data.instrumentIds(), registry
    );

    BacktestConfig config;
    config.initial_cash = 100'000.0;
    BacktestEngine engine{config};
    SmaCrossoverStrategy strategy{/* instrument_index */ 0,
                                  /* short_window */ 2,
                                  /* long_window */ 3};

    const auto result = engine.run(strategy, universe, data);
    std::cout << "Final equity: " << result.finalValuation().equity << '\n';
    std::cout << "Total return: " << result.metrics().total_return << '\n';
    std::cout << "Fills: " << result.fills().size() << '\n';
}
```

Use a fresh strategy instance for each independent run. The engine creates fresh account and order state but does not reset a caller-owned strategy automatically.

---

## Modelling Assumptions & Current Scope

- **Defaults:** unrestricted trading admission, zero slippage and commission, unlimited liquidity, and zero financing rates. Configure these explicitly when modelling trading frictions.
- **Cash-only mode:** long-only, fully funded, immediate settlement. It does not reserve buying power for pending orders, resize unaffordable fills, or model broker margin requirements.
- **Liquidity:** previous-bar volume is a deterministic proxy for opening liquidity, rather than participation in the current bar's realized volume.
- **Valuation:** the backtest loop marks positions using supplied closing prices. The separate model-pricing path is not yet integrated into that loop.
- **Settlement:** futures margin settlement is unsupported and explicitly rejected. European option premium settlement does not imply exercise or expiry processing.
- **Reporting:** volatility and Sharpe annualization use `bars_per_year`; Sharpe assumes a zero risk-free rate. Metrics require a strictly positive equity curve, so a run with nonpositive equity throws during result construction.
- **Data:** examples use in-memory OHLCV matrices. Feed integration, file import, and exchange connectivity are outside the current implementation.

---

## Testing

The GoogleTest suite covers individual components and deterministic end-to-end backtests, including:

- Signal timing, next-bar execution, target reconciliation, and repeated independent runs.
- Long and short accounting, trading costs, partial fills, cash constraints, and financing events.
- Valuation, exposure, concentration, turnover, and performance calculations.
- Graph construction, parameter definitions, type compatibility, and instrument resolution.
- Compiled-plan ownership and recompilation for differently ordered universes.

Tests use explicit expected values to check financial behaviour. Performance benchmarks remain part of the roadmap; the architecture alone is not a throughput guarantee.

---

## Roadmap

- [x] Native C++20 strategy and execution-policy interfaces.
- [x] Portfolio targets, next-bar execution, costs, partial fills, and cash-only admission.
- [x] Financing events, accounting, valuation, risk, and trading activity histories.
- [x] Graph construction, parameter definitions, type analysis, and compiled instrument mappings.
- [x] Runtime parameter overrides and validation per backtest.
- [x] Graph evaluation with independent execution buffers and explicit numerical-error semantics.
- [x] Stateful Lag, SMA, and rolling standard deviation; explicit validity and compiled historical requirements.
- [ ] EMA and further indicators.
- [x] `GraphStrategy` integration with native/graph equivalence tests.
- [ ] Common-subexpression deduplication and further compiler optimizations.
- [ ] Declarative Python API through pybind11, with evaluation remaining in C++.
- [ ] Parallel batch execution with shared immutable plans and worker-local state.
- [ ] Throughput, memory, and parallel-scaling benchmarks.

