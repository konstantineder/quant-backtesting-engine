# PAR-000 serial performance baseline

Build: Release; aarch64-linux-gnu-g++ (Debian 12.2.0-14+deb12u1) 12.2.0
Host: Linux-6.10.14-linuxkit-aarch64-with-glibc2.36; aarch64

Full native results, fresh policy per backtest; setup/import/data loading excluded.
Initialization measures policy creation/destruction; graph build/compile is measured separately.
Graph SMA may emit an initial flat target; other results are checked exactly.
All extra universe slots are valued and included in targets but trade only the first instrument.

| Scenario | Backend | Phase | Median ms/op | ns/bar | Ops/s |
|---|---|---|---:|---:|---:|
| mean-252bars-1assets-w20 | native | initialize | 0.0005 | — | 2000000.0 |
| mean-252bars-1assets-w20 | native | backtest | 0.3183 | 1263.0 | 3141.9 |
| mean-252bars-1assets-w20 | graph | initialize | 0.0010 | — | 1008471.2 |
| mean-252bars-1assets-w20 | graph | backtest | 0.1529 | 606.8 | 6539.5 |
| mean-252bars-1assets-w20 | graph | build_compile | 0.0105 | — | 95465.4 |
| mean-252bars-1assets-w20 | python | initialize | 0.0005 | — | 2142245.1 |
| mean-252bars-1assets-w20 | python | backtest | 1.3312 | 5282.7 | 751.2 |
| mean-252bars-3assets-w20 | native | initialize | 0.0007 | — | 1499700.1 |
| mean-252bars-3assets-w20 | native | backtest | 0.3074 | 1219.8 | 3253.1 |
| mean-252bars-3assets-w20 | graph | initialize | 0.0008 | — | 1199904.0 |
| mean-252bars-3assets-w20 | graph | backtest | 0.1463 | 580.6 | 6834.5 |
| mean-252bars-3assets-w20 | graph | build_compile | 0.0108 | — | 92520.6 |
| mean-252bars-3assets-w20 | python | initialize | 0.0006 | — | 1764913.5 |
| mean-252bars-3assets-w20 | python | backtest | 1.2644 | 5017.6 | 790.9 |
| mean-2514bars-1assets-w20 | native | initialize | 0.0011 | — | 902201.4 |
| mean-2514bars-1assets-w20 | native | backtest | 3.8287 | 1523.0 | 261.2 |
| mean-2514bars-1assets-w20 | graph | initialize | 0.0018 | — | 568698.8 |
| mean-2514bars-1assets-w20 | graph | backtest | 1.9873 | 790.5 | 503.2 |
| mean-2514bars-1assets-w20 | graph | build_compile | 0.0152 | — | 65681.4 |
| mean-2514bars-1assets-w20 | python | initialize | 0.0015 | — | 681849.2 |
| mean-2514bars-1assets-w20 | python | backtest | 14.9463 | 5945.2 | 66.9 |
| mean-2514bars-3assets-w20 | native | initialize | 0.0009 | — | 1131990.0 |
| mean-2514bars-3assets-w20 | native | backtest | 4.0293 | 1602.7 | 248.2 |
| mean-2514bars-3assets-w20 | graph | initialize | 0.0017 | — | 576900.9 |
| mean-2514bars-3assets-w20 | graph | backtest | 1.9441 | 773.3 | 514.4 |
| mean-2514bars-3assets-w20 | graph | build_compile | 0.0171 | — | 58394.2 |
| mean-2514bars-3assets-w20 | python | initialize | 0.0018 | — | 560789.6 |
| mean-2514bars-3assets-w20 | python | backtest | 14.6718 | 5836.1 | 68.2 |
| sma-252bars-1assets-w20 | native | initialize | 0.0004 | — | 2500000.0 |
| sma-252bars-1assets-w20 | native | backtest | 0.1419 | 563.0 | 7048.0 |
| sma-252bars-1assets-w20 | graph | initialize | 0.0004 | — | 2399232.2 |
| sma-252bars-1assets-w20 | graph | backtest | 0.0635 | 252.1 | 15741.8 |
| sma-252bars-1assets-w20 | graph | build_compile | 0.0030 | — | 331499.0 |
| sma-252bars-1assets-w20 | python | initialize | 0.0007 | — | 1500150.0 |
| sma-252bars-1assets-w20 | python | backtest | 0.2401 | 952.8 | 4164.6 |
| sma-252bars-3assets-w20 | native | initialize | 0.0003 | — | 2857142.9 |
| sma-252bars-3assets-w20 | native | backtest | 0.1463 | 580.5 | 6836.4 |
| sma-252bars-3assets-w20 | graph | initialize | 0.0005 | — | 2143163.3 |
| sma-252bars-3assets-w20 | graph | backtest | 0.0717 | 284.5 | 13947.0 |
| sma-252bars-3assets-w20 | graph | build_compile | 0.0045 | — | 222627.9 |
| sma-252bars-3assets-w20 | python | initialize | 0.0007 | — | 1445922.5 |
| sma-252bars-3assets-w20 | python | backtest | 0.2520 | 999.9 | 3968.6 |
| sma-2514bars-1assets-w20 | native | initialize | 0.0004 | — | 2608242.0 |
| sma-2514bars-1assets-w20 | native | backtest | 1.4752 | 586.8 | 677.9 |
| sma-2514bars-1assets-w20 | graph | initialize | 0.0008 | — | 1212121.2 |
| sma-2514bars-1assets-w20 | graph | backtest | 0.6421 | 255.4 | 1557.5 |
| sma-2514bars-1assets-w20 | graph | build_compile | 0.0046 | — | 218971.7 |
| sma-2514bars-1assets-w20 | python | initialize | 0.0008 | — | 1200192.0 |
| sma-2514bars-1assets-w20 | python | backtest | 2.4332 | 967.9 | 411.0 |
| sma-2514bars-3assets-w20 | native | initialize | 0.0007 | — | 1518833.5 |
| sma-2514bars-3assets-w20 | native | backtest | 1.5317 | 609.3 | 652.9 |
| sma-2514bars-3assets-w20 | graph | initialize | 0.0018 | — | 560726.7 |
| sma-2514bars-3assets-w20 | graph | backtest | 0.7162 | 284.9 | 1396.2 |
| sma-2514bars-3assets-w20 | graph | build_compile | 0.0107 | — | 93824.5 |
| sma-2514bars-3assets-w20 | python | initialize | 0.0015 | — | 681849.2 |
| sma-2514bars-3assets-w20 | python | backtest | 2.7569 | 1096.6 | 362.7 |
