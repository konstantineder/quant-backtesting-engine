# MSFT — SMA crossover optimization

In-sample exhaustive grid search; these results are not out-of-sample validation.

- Dataset: /workspaces/quant-backtesting-engine/examples/data/MSFT.csv (2514 bars)
- SHA-256: `e176ea65442319766b308816962b1daa5cbcc1a161c6d3d79d2e8f5c8ae2c0f2`
- Initial cash: 100,000.00
- Costs: 1 bp commission and 2 bps slippage; next-bar-open execution
- Short windows: [5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49]; long windows: [5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103, 104, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 152, 153, 154, 155, 156, 157, 158, 159, 160, 161, 162, 163, 164, 165, 166, 167, 168, 169, 170, 171, 172, 173, 174, 175, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186, 187, 188, 189, 190, 191, 192, 193, 194, 195, 196, 197, 198, 199]
- Grid: 8775; accepted: 7740; skipped: 1035
- Ranked: 7740; excluded: 0
- Objective: maximize Sharpe (risk-free rate = 0)

| Candidate | Short | Long | Sharpe | Total return | CAGR | Max drawdown |
|---|---:|---:|---:|---:|---:|---:|
| sma-6175 | 36 | 135 | 1.081 | 735.59% | 23.72% | 28.31% |
| sma-6369 | 37 | 134 | 1.075 | 721.22% | 23.51% | 28.24% |
| sma-7193 | 41 | 178 | 1.074 | 751.73% | 23.96% | 28.06% |
| sma-5786 | 34 | 136 | 1.071 | 713.43% | 23.39% | 28.06% |
| sma-5980 | 35 | 135 | 1.069 | 716.47% | 23.44% | 28.31% |

## Plots

![Sharpe grid](sharpe-heatmap.svg)

![Total-return grid](return-heatmap.svg)

![Short-window sensitivity at the selected long window](short-window-curve.svg)

![Selected strategy and Buy & Hold](selected-backtest.svg)

The selected strategy is rerun once with identical settings for full histories; Buy & Hold uses the same costs and starting cash.
