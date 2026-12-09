"""Fetch and freeze real daily Yahoo Finance OHLCV for offline benchmarks."""
import argparse
import datetime as dt
import hashlib
import json
from pathlib import Path

import numpy as np
import yfinance as yf


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tickers", nargs="+", default=["MSFT", "AAPL", "SPY"])
    parser.add_argument("--start", default="2016-01-01")
    parser.add_argument("--end", default="2026-01-01", help="Exclusive end date")
    parser.add_argument("--output", type=Path, default=Path(__file__).parent / "data")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    # Store yfinance's cookie database in the task's writable data directory.
    yf.set_tz_cache_location(str(args.output / ".yfinance-cache"))
    manifest = {"provider": "Yahoo Finance", "library": "yfinance", "version": yf.__version__,
                "retrieved_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
                "requested_start": args.start, "requested_end_exclusive": args.end,
                "interval": "1d", "auto_adjust": False, "repair": False, "datasets": []}
    for ticker in args.tickers:
        frame = yf.download(ticker, start=args.start, end=args.end, interval="1d",
                            auto_adjust=False, repair=False, actions=False,
                            progress=False, threads=False, multi_level_index=False)
        if frame is None or frame.empty:
            raise RuntimeError(f"Yahoo Finance returned no data for {ticker}; no synthetic fallback is used")
        frame = frame[["Open", "High", "Low", "Close", "Volume"]].copy()
        values = frame.to_numpy(dtype=float)
        if not np.isfinite(values).all() or (values[:, :4] <= 0).any() or (values[:, 4] < 0).any():
            raise ValueError(f"Invalid OHLCV observations for {ticker}; no filling or dropping is performed")
        if not frame.index.is_monotonic_increasing or frame.index.has_duplicates:
            raise ValueError("Dates must be strictly increasing")
        first, last = frame.index[0].date(), frame.index[-1].date()
        # Ten full requested calendar years; allow the endpoint trading-day
        # gaps around New Year without requiring observations on holidays.
        start, end = dt.date.fromisoformat(args.start), dt.date.fromisoformat(args.end)
        if ((end - start).days < 10 * 365 or (last - first).days < 10 * 365 - 7
                or len(frame) < 2400 or first > start + dt.timedelta(days=7)
                or last < end - dt.timedelta(days=7)):
            raise ValueError(f"{ticker}: less than ten calendar years of daily trading observations")
        frame.index = frame.index.strftime("%Y-%m-%d")
        frame.index.name = "Date"
        path = args.output / f"{ticker}.csv"
        frame.to_csv(path, float_format="%.17g", lineterminator="\n")
        entry = {"ticker": ticker, "file": path.name, "rows": len(frame),
                 "first": first.isoformat(), "last": last.isoformat(),
                 "calendar_days": (last - first).days,
                 "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                 "source": f"https://finance.yahoo.com/quote/{ticker}/history/"}
        manifest["datasets"].append(entry)
        print(json.dumps(entry), flush=True)
    (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
