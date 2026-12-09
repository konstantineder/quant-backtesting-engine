# TS-001.P.1: measured Yahoo Finance benchmark results

Recorded: 2026-12-09T07:08:10.063839+00:00

Host: arm64; macOS-27.2.1-arm64-arm-64bit-Mach-O.
Compiler: Apple LLVM 17.0.0 (clang-1700.6.4.2); Release build.

Seven samples after one untimed warm-up; batch=100. Preparation and data loading are excluded.
For kernels, an operation is one update; for graphs and backtests, one bar across the complete universe.
For compile and runtime initialization, an operation is one compile or one initialization plus destruction.

| Yahoo ticker | First | Last | Daily bars |
|---|---|---|---:|
| MSFT | 2020-01-02 | 2025-12-31 | 1508 |
| AAPL | 2020-01-02 | 2025-12-31 | 1508 |
| SPY | 2020-01-02 | 2025-12-31 | 1508 |

MSFT supplies single-instrument and kernel inputs; the three aligned series supply the multi-instrument case.
The input snapshot is frozen and SHA-256 verified. These are execution benchmarks, not strategy-return claims.
The backtest workload measures GraphStrategy constructed with low-level symbolic nodes. Standalone native policies are compared against Python graphs in examples/compare_strategies.py and the Python tests.

| Workload | Window | Instruments | Median ns/op | Min–max ns/op | Ops/s | C++ new calls/op |
|---|---:|---:|---:|---:|---:|---:|
| lag_ordinary | 5 | 1 | 3.68 | 3.56–4.30 | 271,731,786 | 0.0000 |
| sma_ordinary | 5 | 1 | 5.53 | 5.12–6.23 | 180,770,264 | 0.0000 |
| rolling_std_ordinary | 5 | 1 | 19.63 | 18.53–21.49 | 50,943,072 | 0.0000 |
| sma_forced_rebuild | 5 | 1 | 6.58 | 6.54–6.86 | 151,939,547 | 0.0000 |
| rolling_std_forced_rebuild | 5 | 1 | 18.85 | 17.88–20.81 | 53,051,891 | 0.0000 |
| graph | 5 | 1 | 48.29 | 45.60–50.08 | 20,706,819 | 0.0000 |
| graph_nested | 5 | 1 | 75.09 | 74.71–78.06 | 13,316,800 | 0.0000 |
| lag_ordinary | 20 | 1 | 2.30 | 1.69–2.90 | 434,009,290 | 0.0000 |
| sma_ordinary | 20 | 1 | 3.73 | 3.53–3.77 | 268,068,873 | 0.0000 |
| rolling_std_ordinary | 20 | 1 | 15.48 | 14.36–15.82 | 64,590,491 | 0.0000 |
| sma_forced_rebuild | 20 | 1 | 18.11 | 17.90–19.66 | 55,229,598 | 0.0000 |
| rolling_std_forced_rebuild | 20 | 1 | 24.03 | 23.52–25.65 | 41,619,174 | 0.0000 |
| graph | 20 | 1 | 46.65 | 45.09–47.26 | 21,436,060 | 0.0000 |
| graph_nested | 20 | 1 | 76.39 | 72.63–83.00 | 13,089,946 | 0.0000 |
| lag_ordinary | 100 | 1 | 1.43 | 1.23–1.46 | 701,395,349 | 0.0000 |
| sma_ordinary | 100 | 1 | 3.89 | 3.79–5.51 | 256,771,759 | 0.0000 |
| rolling_std_ordinary | 100 | 1 | 15.39 | 14.95–17.07 | 64,978,994 | 0.0000 |
| sma_forced_rebuild | 100 | 1 | 141.76 | 132.55–148.94 | 7,054,423 | 0.0000 |
| rolling_std_forced_rebuild | 100 | 1 | 135.90 | 132.92–154.31 | 7,358,492 | 0.0000 |
| graph | 100 | 1 | 46.08 | 45.51–47.02 | 21,701,745 | 0.0000 |
| graph_nested | 100 | 1 | 72.26 | 71.86–74.56 | 13,839,360 | 0.0000 |
| lag_ordinary | 252 | 1 | 2.50 | 2.28–2.59 | 400,753,672 | 0.0000 |
| sma_ordinary | 252 | 1 | 3.98 | 3.52–4.12 | 251,455,708 | 0.0000 |
| rolling_std_ordinary | 252 | 1 | 14.65 | 14.38–15.27 | 68,263,588 | 0.0000 |
| sma_forced_rebuild | 252 | 1 | 432.89 | 431.22–448.61 | 2,310,078 | 0.0000 |
| rolling_std_forced_rebuild | 252 | 1 | 366.63 | 353.95–394.61 | 2,727,520 | 0.0000 |
| graph | 252 | 1 | 44.63 | 44.53–45.87 | 22,404,775 | 0.0000 |
| graph_nested | 252 | 1 | 70.06 | 68.64–70.48 | 14,272,588 | 0.0000 |
| graph_nested | 20 | 3 | 215.75 | 215.05–220.09 | 4,634,949 | 0.0000 |
| runtime_init_destroy | 20 | 3 | 417.50 | 376.66–424.58 | 2,395,210 | 20.0000 |
| compile | 20 | 1 | 276.67 | 273.75–280.83 | 3,614,414 | 8.0000 |
| backtest | 20 | 1 | 197.80 | 195.95–201.01 | 5,055,504 | 2.8859 |

The ordinary samples contain 1,508 updates per independently prepared state and remain below the periodic rebuild interval.
Forced-rebuild samples deliberately trigger a rebuild on every observation, exposing its O(window) cost separately.
Allocation instrumentation counts C++ new/new[] and aligned new; it does not count C malloc/Eigen allocations.

CompiledNode: 40 bytes; Observation: 16 bytes.
The example three-instrument nested plan has 36 nodes (1440 bytes of node payload). Its per-runtime history payload is 3024 bytes, excluding vector/state metadata and result buffers.
Peak RSS for this entire benchmark process: 9,551,872 bytes; this is not per-runtime memory.

No concurrent scaling measurement or parallel batch infrastructure is included; TS-001.P.2 remains open.
