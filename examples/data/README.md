# Frozen example data

`MSFT.csv` contains 2,514 daily OHLCV observations from 2016-01-04 through
2025-12-31. It is the fixed input for `examples/plot_backtest.py` and the Docker
default report. The file is included in the repository so both work offline.

The data was copied unchanged from the local Yahoo Finance benchmark download.
`manifest.json` preserves its provider, retrieval timestamp, download settings,
and SHA-256 checksum. Prices were downloaded with `auto_adjust=False`; the
example does not represent a dividend-reinvested total-return benchmark.

To refresh deliberately, run `benchmarks/download_yahoo.py` in an environment
with `yfinance` installed, copy the new MSFT CSV here, and update the manifest's
MSFT entry together with it. Normal builds and tests never refresh this file.
