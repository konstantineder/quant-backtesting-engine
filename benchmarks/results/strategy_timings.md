# Nativ versus Graph: gemessene Python-API-Laufzeiten

Zeitpunkt: 2026-12-09T07:14:01.290069+00:00; System: macOS-27.2.1-arm64-arm-64bit-Mach-O.
Daten: MSFT, 1508 tägliche Bars; SHA-256 `3616cc5567d0b0fff6c4f195d1a3ea1afc131899c0b8a6faba4e7eab1e1da519`.
Python-Modul (Release): `/Users/konstantineder/Documents/projects/quant-backtesting-engine/build-python/python/backtesting/_backtesting.cpython-313-darwin.so`.

Median aus 9 Samples mit je 40 Aufrufen; fünf Warm-up-Aufrufe pro Pfad, alternierende Messreihenfolge, Python-GC während der Messung deaktiviert.
Alle Strategiepaare wurden vorab auf exakt gleiche Signale, Fills und Accounting-Ergebnisse geprüft.

| Strategie | Messung | Nativ, ms | Graph, ms | Nativ/Graph |
|---|---|---:|---:|---:|
| Mean reversion (20) | construct | 0.0002 | 0.0058 | 0.03 |
| Mean reversion (20) | signals | 0.1217 | 0.1815 | 0.67 |
| Mean reversion (20) | backtest | 0.2529 | 0.3178 | 0.80 |
| Mean reversion (252) | construct | 0.0002 | 0.0058 | 0.03 |
| Mean reversion (252) | signals | 1.0120 | 0.1590 | 6.36 |
| Mean reversion (252) | backtest | 1.1454 | 0.2874 | 3.98 |
| SMA (5/20) | construct | 0.0002 | 0.0024 | 0.08 |
| SMA (5/20) | signals | 0.0697 | 0.0826 | 0.84 |
| SMA (5/20) | backtest | 0.2018 | 0.2189 | 0.92 |
| SMA (50/252) | construct | 0.0002 | 0.0022 | 0.08 |
| SMA (50/252) | signals | 0.5948 | 0.0769 | 7.73 |
| SMA (50/252) | backtest | 0.7461 | 0.1965 | 3.80 |

Ein Verhältnis Nativ/Graph über 1 bedeutet einen schnelleren Graph-Pfad.

`construct`: nativer Konfigurationskonstruktor beziehungsweise Python-Graphbau einschließlich Kompilierung.
`signals`: kompletter Signallauf ohne Engine; enthält pybind-Aufruf, frische Instanz/Runtime, Target-Vektoren und Python-Listen-Konvertierung.
`backtest`: kompletter Lauf einschließlich Engine, Kosten (1 bp Commission, 2 bp Slippage), Metriken und nativer Accounting-Historien-Rekonstruktion.
Rückgabeobjekte werden innerhalb der Zeitmessung zerstört. Zugriffe auf Ergebnislisten/-felder nach dem Backtest sind nicht enthalten.
Datenladen und Imports liegen außerhalb aller Messungen. Graphbau/Kompilierung sind außerhalb von signals/backtest; jede Auswertung beginnt mit frischem Zustand.

Beide Pfade rechnen während der Auswertung in C++. Native Mean-Reversion-/SMA-Policies berechnen Fenster direkt (O(window)); Graph-SMA/Std werden inkrementell fortgeschrieben. Die Messung vergleicht somit die vorhandenen Implementierungen; sie isoliert nicht ausschließlich Graph-Dispatch gegenüber einer identisch inkrementellen nativen Policy.
Die kleine Zeitreihe liegt nach Warm-up im Speicher. Ergebnisse sind rechner-, Build- und strategieabhängig; keine Parallelitätsmessung.
