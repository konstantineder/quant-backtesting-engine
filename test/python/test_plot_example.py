"""Pair data must stay date-aligned before entering the native engine."""
import csv

import pytest
from plot_backtest import load_pair_csv


def write_prices(path, samples):
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(("Date", "Open", "High", "Low", "Close", "Volume"))
        for date, close in samples:
            writer.writerow((date, close - 1, close + 2, close - 2, close, close * 10))


def test_pair_csv_joins_common_dates_and_preserves_every_ohlcv_column(tmp_path):
    first, second = tmp_path / "AAPL.csv", tmp_path / "MSFT.csv"
    write_prices(first, [("2024-01-01", 100), ("2024-01-02", 110), ("2024-01-04", 120)])
    write_prices(second, [("2024-01-02", 200), ("2024-01-03", 210), ("2024-01-04", 220)])
    data = load_pair_csv(first, second, "AAPL", "MSFT")
    assert data.instruments == ["AAPL", "MSFT"]
    assert data.dates == ["2024-01-02", "2024-01-04"]
    assert data.ohlcv("AAPL").tolist() == [[109, 112, 108, 110, 1100], [119, 122, 118, 120, 1200]]
    assert data.ohlcv("MSFT").tolist() == [[199, 202, 198, 200, 2000], [219, 222, 218, 220, 2200]]


def test_pair_csv_rejects_missing_overlap_and_identical_instruments(tmp_path):
    first, second = tmp_path / "AAPL.csv", tmp_path / "MSFT.csv"
    write_prices(first, [("2024-01-01", 100)])
    write_prices(second, [("2024-01-02", 200)])
    with pytest.raises(ValueError, match="common dates"):
        load_pair_csv(first, second, "AAPL", "MSFT")
    with pytest.raises(ValueError, match="different instruments"):
        load_pair_csv(first, first, "AAPL", "AAPL")
