# Frozen example data

`MSFT.csv`, `AAPL.csv`, and `SPY.csv` each contain 2,514 daily OHLCV observations
from 2016-01-04 through 2025-12-31. MSFT is the fixed input for `examples/plot_backtest.py` and the Docker
default report. All three fixtures are included so examples and ten-year
regression tests work offline, including in a fresh checkout.

The data was copied unchanged from the local Yahoo Finance benchmark download.
`manifest.json` preserves its provider, retrieval timestamp, download settings,
and SHA-256 checksum. Prices were downloaded with `auto_adjust=False`; the
example does not represent a dividend-reinvested total-return benchmark.

To refresh deliberately, run `benchmarks/download_yahoo.py` in an environment
with `yfinance` installed, copy the refreshed CSVs here, and update their
manifest entries together.
Normal builds and tests never refresh these files.
