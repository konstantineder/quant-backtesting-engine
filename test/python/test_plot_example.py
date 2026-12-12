"""The plot example loads OHLCV data and exports a report without a display."""
import csv
from pathlib import Path
import subprocess
import sys
import xml.etree.ElementTree as ET

from plot_backtest import load_csv


def write_prices(path, samples):
    with path.open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(("Date", "Open", "High", "Low", "Close", "Volume"))
        for date, close in samples:
            writer.writerow((date, close - 1, close + 2, close - 2, close, close * 10))


def test_csv_preserves_dates_instrument_and_every_ohlcv_column(tmp_path):
    prices = tmp_path / "MSFT.csv"
    write_prices(prices, [("2024-01-02", 100), ("2024-01-03", 110)])

    data = load_csv(prices, "MSFT")

    assert data.instruments == ["MSFT"]
    assert data.dates == ["2024-01-02", "2024-01-03"]
    assert data.ohlcv("MSFT").tolist() == [
        [99, 102, 98, 100, 1000],
        [109, 112, 108, 110, 1100],
    ]


def test_plot_example_exports_selected_panels_with_benchmark(tmp_path):
    prices = tmp_path / "MSFT.csv"
    write_prices(prices, [(f"2024-01-{day:02d}", 100 + day) for day in range(1, 31)])
    output = tmp_path / "overview.svg"
    root = Path(__file__).resolve().parents[2]

    completed = subprocess.run([
        sys.executable, str(root / "examples/plot_backtest.py"),
        "--csv", str(prices), "--instrument", "MSFT",
        "--benchmark", "--panels", "prices", "equity", "performance",
        "--output", str(output),
    ], cwd=root, capture_output=True, text=True)

    assert completed.returncode == 0, completed.stdout + completed.stderr
    assert ET.parse(output).getroot().tag == "{http://www.w3.org/2000/svg}svg"
