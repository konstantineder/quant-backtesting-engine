# Nativ versus Graph: gemessene Python-API-Laufzeiten

Zeitpunkt: 2026-12-09T09:43:34.555403+00:00; System: macOS-27.2.1-arm64-arm-64bit-Mach-O.
Daten: MSFT, 2514 tägliche Bars; SHA-256 `e176ea65442319766b308816962b1daa5cbcc1a161c6d3d79d2e8f5c8ae2c0f2`.
Python-Modul (Release): `/Users/konstantineder/Documents/projects/quant-backtesting-engine/build-python/python/backtesting/_backtesting.cpython-313-darwin.so`.

Median aus 9 Samples mit je 40 Aufrufen; fünf Warm-up-Aufrufe pro Pfad, alternierende Messreihenfolge, Python-GC während der Messung deaktiviert.
Alle Strategiepaare wurden vorab auf exakt gleiche Signale, Fills und Accounting-Ergebnisse geprüft.

| Strategie | Messung | Nativ, ms | Graph, ms | Nativ/Graph |
|---|---|---:|---:|---:|
| Mean reversion (20) | construct | 0.0002 | 0.0057 | 0.03 |
| Mean reversion (20) | signals | 0.2041 | 0.3015 | 0.68 |
| Mean reversion (20) | backtest | 0.3540 | 0.4658 | 0.76 |
| Mean reversion (252) | construct | 0.0002 | 0.0057 | 0.03 |
| Mean reversion (252) | signals | 1.8157 | 0.2754 | 6.59 |
| Mean reversion (252) | backtest | 1.8936 | 0.4085 | 4.64 |
| SMA (5/20) | construct | 0.0002 | 0.0023 | 0.08 |
| SMA (5/20) | signals | 0.1172 | 0.1379 | 0.85 |
| SMA (5/20) | backtest | 0.2710 | 0.2939 | 0.92 |
| SMA (50/252) | construct | 0.0002 | 0.0022 | 0.08 |
| SMA (50/252) | signals | 1.0297 | 0.1229 | 8.38 |
| SMA (50/252) | backtest | 1.1661 | 0.2528 | 4.61 |

Ein Verhältnis Nativ/Graph über 1 bedeutet einen schnelleren Graph-Pfad.

`construct`: nativer Konfigurationskonstruktor beziehungsweise Python-Graphbau einschließlich Kompilierung.
`signals`: kompletter Signallauf ohne Engine; enthält pybind-Aufruf, frische Instanz/Runtime, Target-Vektoren und Python-Listen-Konvertierung.
`backtest`: kompletter Lauf einschließlich Engine, Kosten (1 bp Commission, 2 bp Slippage), nativer BacktestResult-Erzeugung und Metriken. Kein Accounting-Replay in den Bindings.
Rückgabeobjekte werden innerhalb der Zeitmessung zerstört. Zugriffe auf Ergebnislisten/-felder nach dem Backtest sind nicht enthalten.
Engine, Konfiguration, Universe und ExecutionModel werden einmal vor den Backtest-Messungen erzeugt. Frische Strategieinstanzen werden innerhalb des gemessenen Aufrufs erzeugt.
Datenladen und Imports liegen außerhalb aller Messungen. Graphbau/Kompilierung sind außerhalb von signals/backtest; jede Auswertung beginnt mit frischem Zustand.

Beide Pfade rechnen während der Auswertung in C++. Native Mean-Reversion-/SMA-Policies berechnen Fenster direkt (O(window)); Graph-SMA/Std werden inkrementell fortgeschrieben. Die Messung vergleicht somit die vorhandenen Implementierungen; sie isoliert nicht ausschließlich Graph-Dispatch gegenüber einer identisch inkrementellen nativen Policy.
Die kleine Zeitreihe liegt nach Warm-up im Speicher. Ergebnisse sind rechner-, Build- und strategieabhängig; keine Parallelitätsmessung.
