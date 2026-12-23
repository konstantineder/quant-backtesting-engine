# PAR-003 native batch binding measurements

32 candidates, 2514 bars each, 3 universe slots; Release build.
Same PAR-000 scenarios, two warmups, rotated measurement order. No Python per-bar callbacks.
serial_calls and batch_N include execution, conversion of metric fields, and result destruction.
job_creation is separate, excluded from execution paths. Batch argument conversion and result export
are included in batch_N; they are not isolated from C++ compute/wait time by this measurement.
Backtests trade the first instrument; all slots participate in valuation. Returned histories are not retained.
cProfile is a separate mode and cannot attribute aggregate native time to C++ hotspots.

| Case | Path | Median ms/batch | ns/candidate |
|---|---|---:|---:|
| mean-native | serial_calls | 117.848 | 3682759 |
| mean-native | job_creation | 0.056 | 1762 |
| mean-native | batch_1 | 118.860 | 3714380 |
| mean-native | batch_2 | 60.975 | 1905478 |
| mean-native | batch_4 | 33.695 | 1052960 |
| mean-graph | serial_calls | 57.160 | 1786256 |
| mean-graph | job_creation | 0.045 | 1410 |
| mean-graph | batch_1 | 57.144 | 1785751 |
| mean-graph | batch_2 | 29.693 | 927915 |
| mean-graph | batch_4 | 16.726 | 522674 |
| sma-native | serial_calls | 47.271 | 1477225 |
| sma-native | job_creation | 0.040 | 1242 |
| sma-native | batch_1 | 47.657 | 1489292 |
| sma-native | batch_2 | 23.950 | 748444 |
| sma-native | batch_4 | 13.394 | 418559 |
| sma-graph | serial_calls | 20.937 | 654273 |
| sma-graph | job_creation | 0.028 | 883 |
| sma-graph | batch_1 | 21.070 | 658447 |
| sma-graph | batch_2 | 10.499 | 328108 |
| sma-graph | batch_4 | 6.032 | 188484 |
