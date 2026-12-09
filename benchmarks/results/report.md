# TS-001.P.1: measured Yahoo Finance benchmark results

Recorded: 2026-12-09T07:57:27.012692+00:00

Host: arm64; macOS-27.2.1-arm64-arm-64bit-Mach-O.
Compiler: Apple LLVM 17.0.0 (clang-1700.6.4.2); Release build.

Seven samples after one untimed warm-up; batch=100. Preparation and data loading are excluded.
For kernels, an operation is one update; for graphs and backtests, one bar across the complete universe.
For compile and runtime initialization, an operation is one compile or one initialization plus destruction.

| Yahoo ticker | First | Last | Daily bars |
|---|---|---|---:|
| MSFT | 2016-01-04 | 2025-12-31 | 2514 |
| AAPL | 2016-01-04 | 2025-12-31 | 2514 |
| SPY | 2016-01-04 | 2025-12-31 | 2514 |

MSFT supplies single-instrument and kernel inputs; the three aligned series supply the multi-instrument case.
The input snapshot is frozen and SHA-256 verified. These are execution benchmarks, not strategy-return claims.
The backtest workload measures GraphStrategy constructed with low-level symbolic nodes. Standalone native policies are compared against Python graphs in examples/compare_strategies.py and the Python tests.

| Workload | Window | Instruments | Median ns/op | Min–max ns/op | Ops/s | C++ new calls/op |
|---|---:|---:|---:|---:|---:|---:|
| lag_ordinary | 5 | 1 | 3.92 | 3.91–4.25 | 255,422,911 | 0.0000 |
| sma_ordinary | 5 | 1 | 5.52 | 3.90–5.78 | 181,085,823 | 0.0000 |
| rolling_std_ordinary | 5 | 1 | 18.13 | 16.82–19.88 | 55,167,365 | 0.0000 |
| sma_forced_rebuild | 5 | 1 | 6.29 | 6.23–6.76 | 158,945,924 | 0.0000 |
| rolling_std_forced_rebuild | 5 | 1 | 17.12 | 16.62–18.93 | 58,425,441 | 0.0000 |
| graph | 5 | 1 | 50.37 | 46.58–73.19 | 19,853,572 | 0.0000 |
| graph_nested | 5 | 1 | 70.59 | 69.13–71.73 | 14,165,575 | 0.0000 |
| lag_ordinary | 20 | 1 | 2.30 | 2.28–2.39 | 434,290,650 | 0.0000 |
| sma_ordinary | 20 | 1 | 3.98 | 3.93–4.45 | 251,159,389 | 0.0000 |
| rolling_std_ordinary | 20 | 1 | 14.66 | 14.40–16.06 | 68,200,925 | 0.0000 |
| sma_forced_rebuild | 20 | 1 | 17.88 | 17.87–17.98 | 55,918,484 | 0.0000 |
| rolling_std_forced_rebuild | 20 | 1 | 23.39 | 23.07–26.53 | 42,755,102 | 0.0000 |
| graph | 20 | 1 | 43.80 | 43.13–44.12 | 22,832,404 | 0.0000 |
| graph_nested | 20 | 1 | 70.43 | 69.06–70.69 | 14,198,410 | 0.0000 |
| lag_ordinary | 100 | 1 | 2.28 | 2.27–2.30 | 437,788,420 | 0.0000 |
| sma_ordinary | 100 | 1 | 3.67 | 3.65–3.75 | 272,582,081 | 0.0000 |
| rolling_std_ordinary | 100 | 1 | 14.50 | 14.39–15.02 | 68,980,656 | 0.0000 |
| sma_forced_rebuild | 100 | 1 | 139.69 | 133.43–145.50 | 7,158,569 | 0.0000 |
| rolling_std_forced_rebuild | 100 | 1 | 133.85 | 132.85–139.47 | 7,471,210 | 0.0000 |
| graph | 100 | 1 | 43.83 | 43.27–44.26 | 22,813,672 | 0.0000 |
| graph_nested | 100 | 1 | 68.86 | 67.52–70.62 | 14,521,370 | 0.0000 |
| lag_ordinary | 252 | 1 | 2.30 | 2.28–2.36 | 434,729,228 | 0.0000 |
| sma_ordinary | 252 | 1 | 2.73 | 2.64–3.64 | 365,916,494 | 0.0000 |
| rolling_std_ordinary | 252 | 1 | 14.53 | 14.43–15.41 | 68,837,428 | 0.0000 |
| sma_forced_rebuild | 252 | 1 | 432.02 | 430.35–436.33 | 2,314,704 | 0.0000 |
| rolling_std_forced_rebuild | 252 | 1 | 353.98 | 352.16–358.18 | 2,825,050 | 0.0000 |
| graph | 252 | 1 | 43.49 | 42.74–49.67 | 22,994,690 | 0.0000 |
| graph_nested | 252 | 1 | 67.50 | 66.44–72.57 | 14,815,360 | 0.0000 |
| graph_nested | 20 | 3 | 207.61 | 203.54–215.49 | 4,816,761 | 0.0000 |
| runtime_init_destroy | 20 | 3 | 392.08 | 387.91–398.34 | 2,550,500 | 20.0000 |
| compile | 20 | 1 | 250.00 | 249.17–253.33 | 4,000,000 | 8.0000 |
| backtest | 20 | 1 | 194.12 | 189.79–196.14 | 5,151,419 | 2.8890 |

The ordinary samples contain 2,514 updates per independently prepared state and remain below the periodic rebuild interval.
Forced-rebuild samples deliberately trigger a rebuild on every observation, exposing its O(window) cost separately.
Allocation instrumentation counts C++ new/new[] and aligned new; it does not count C malloc/Eigen allocations.

CompiledNode: 40 bytes; Observation: 16 bytes.
The example three-instrument nested plan has 36 nodes (1440 bytes of node payload). Its per-runtime history payload is 3024 bytes, excluding vector/state metadata and result buffers.
Peak RSS for this entire benchmark process: 9,551,872 bytes; this is not per-runtime memory.

No concurrent scaling measurement or parallel batch infrastructure is included; TS-001.P.2 remains open.
