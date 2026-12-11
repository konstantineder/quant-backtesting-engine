"""OHLC geometry, actual signal bars, native benchmarks and selectable panels."""
import io

import numpy as np
import pytest
import backtesting as bt

matplotlib = pytest.importorskip("matplotlib")
matplotlib.use("Agg")
from matplotlib import pyplot as plt
from matplotlib.dates import date2num
from backtesting import plotting


@pytest.fixture(autouse=True)
def close_figures():
    yield
    plt.close("all")


@pytest.fixture
def report_data():
    close = np.array([[100., 200.], [110., 210.], [120., 190.], [115., 195.], [118., 200.]])
    data = bt.HistoricalMarketData([f"2024-01-0{i}" for i in range(1, 6)], ["AAPL", "MSFT"],
        close - 1, close + 2, close - 2, close, np.ones_like(close) * 100)
    universe = bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))
    engine = bt.BacktestEngine(bt.BacktestConfig(initial_cash=1000., bars_per_year=4.))
    execution = bt.ExecutionModel(1, 2)

    class Signals:
        def on_bar(self, context):
            if context.bar_index == 0:
                return bt.TargetQuantities([2., -1.])
            if context.bar_index == 2:
                return bt.TargetQuantities([0., 0.])
            if context.bar_index == 4:
                return bt.TargetWeights([1., 0.])
            return None

    return engine.run(Signals(), universe, data, execution), data, engine, execution


def test_price_bars_and_markers_use_decision_dates_instead_of_fills(report_data):
    result, data, _, _ = report_data
    ax = plotting.prices(result, data, instrument="AAPL")
    dates = date2num(np.array(data.dates, dtype="datetime64[D]"))
    segments = ax.collections[0].get_segments()
    assert len(segments) == 3 * data.num_bars
    np.testing.assert_array_equal(segments[0], [[dates[0], 98.], [dates[0], 102.]])
    markers = {collection.get_label(): collection.get_offsets() for collection in ax.collections[1:]}
    np.testing.assert_array_equal(markers["Long target"], [[dates[0], 100.], [dates[4], 118.]])
    assert "Flat target" not in markers
    assert sum(len(points) for points in markers.values()) == 2
    assert [signal.bar_index for signal in result.signals] == [0, 2, 4]
    assert [fill.bar_index for fill in result.fills] == [1, 1, 3, 3]
    assert result.signals[0].target_kind == bt.TargetKind.QUANTITIES
    assert result.signals[-1].target_kind == bt.TargetKind.WEIGHTS
    assert result.instruments == ["AAPL", "MSFT"]
    with pytest.raises(AttributeError):
        result.signals[0].bar_index = 1
    copied = data.ohlcv("AAPL")
    copied[:] = 0
    assert data.ohlcv(0)[0, 3] == 100.


def test_equity_and_performance_use_native_benchmark_metrics(report_data):
    result, data, engine, execution = report_data
    benchmark = plotting.buy_and_hold(data, config=engine.config, execution_model=execution)
    assert benchmark.signals[0].targets == [.5, .5]
    assert len(benchmark.signals) == 1 and len(benchmark.fills) == 2
    ax = plotting.equity(result, benchmark=benchmark)
    np.testing.assert_array_equal(ax.lines[0].get_ydata(), result.equity_curve)
    np.testing.assert_array_equal(ax.lines[1].get_ydata(), benchmark.equity_curve)
    table_ax = plotting.performance(result, benchmark=benchmark)
    cells = table_ax.tables[0].get_celld()
    assert cells[0, 1].get_text().get_text() == "Buy & Hold"
    assert cells[1, 0].get_text().get_text() == f"{result.metrics.total_return:.2%}"
    assert cells[1, 1].get_text().get_text() == f"{benchmark.metrics.total_return:.2%}"
    assert cells[2, 0].get_text().get_text() == f"{result.metrics.annual_return:.2%}"
    assert result.metrics.annual_return == pytest.approx(result.metrics.total_return)
    assert cells[7, 0].get_text().get_text() == f"{result.final_valuation.total_fees:,.2f}"


def test_panels_instruments_existing_axes_and_export_are_selectable(report_data, monkeypatch):
    result, data, engine, execution = report_data
    benchmark = plotting.buy_and_hold(data, config=engine.config, execution_model=execution)
    monkeypatch.setattr(plt, "show", lambda: pytest.fail("Unexpected show"))
    figure = plotting.overview(result, data=data, benchmark=benchmark,
        panels=("prices", "equity", "performance"), instruments=["MSFT", "AAPL"], show_benchmark=True)
    assert len(figure.axes) == 4
    assert figure.axes[0].get_title().startswith("MSFT")
    assert figure.axes[1].get_title().startswith("AAPL")
    assert len(figure.axes[2].lines) == 2 and len(figure.axes[3].tables) == 1
    assert any(label.get_visible() for label in figure.axes[2].get_xticklabels())
    for extension in ("png", "svg"):
        output = io.BytesIO()
        figure.savefig(output, format=extension)
        assert output.getbuffer().nbytes > 1000
    assert len(plotting.overview(result, panels=("performance",)).axes) == 1
    default = plotting.overview(result, benchmark=benchmark, panels=("equity", "performance"))
    assert len(default.axes[0].lines) == 1
    assert default.axes[1].tables[0].get_celld()[0, 1].get_text().get_text() == "Buy & Hold"
    other, ax = plt.subplots()
    assert plotting.prices(result, data, ax=ax) is ax
    assert plotting.performance(result, ax=ax) is ax
    assert ax.figure is other


@pytest.mark.parametrize("panels", [(), ("prices", "prices"), ("unknown",)])
def test_invalid_panel_selection_is_rejected(report_data, panels):
    with pytest.raises(ValueError):
        plotting.overview(report_data[0], panels=panels)


def test_misalignment_and_missing_signal_history_are_explicit(report_data):
    result, data, engine, execution = report_data
    with pytest.raises(ValueError, match="market data"):
        plotting.overview(result, panels=("prices",))
    with pytest.raises(ValueError):
        plotting.overview(result, data=data, panels=("prices",), instruments=[])
    with pytest.raises(ValueError):
        plotting.prices(result, data, instrument="UNKNOWN")
    config = engine.config
    config.record_signals = False
    no_signals = plotting.buy_and_hold(data, config=config, execution_model=execution)
    assert not no_signals.signals_recorded and not no_signals.signals
    with pytest.raises(ValueError, match="not recorded"):
        plotting.prices(no_signals, data)
    assert plotting.prices(no_signals, data, show_signals=False)
    wrong_config = engine.config
    wrong_config.initial_cash = 2000.
    wrong = plotting.buy_and_hold(data, config=wrong_config)
    with pytest.raises(ValueError, match="initial equity"):
        plotting.equity(result, benchmark=wrong)
    wrong_config.initial_cash, wrong_config.bars_per_year = 1000., 12.
    wrong = plotting.buy_and_hold(data, config=wrong_config)
    with pytest.raises(ValueError, match="frequencies"):
        plotting.performance(result, benchmark=wrong)
    bad_ids = bt.HistoricalMarketData(data.dates, ["MSFT", "AAPL"],
        np.ones((5, 2)), np.ones((5, 2)), np.ones((5, 2)), np.ones((5, 2)), np.ones((5, 2)))
    with pytest.raises(ValueError, match="instrument order"):
        plotting.prices(result, bad_ids)


def test_buy_and_hold_uses_next_open_and_native_admission():
    price = np.array([100., 110., 120.])
    data = bt.HistoricalMarketData(["2024-01-01", "2024-01-02", "2024-01-03"], ["AAPL"],
                                   price, price, price, price, np.ones(3))
    benchmark = plotting.buy_and_hold(data, config=bt.BacktestConfig(initial_cash=1000.))
    assert benchmark.equity_curve == [1000., 1000., 1100.]
    assert benchmark.fills[0].bar_index == 1 and benchmark.fills[0].price == 110.
    constrained = plotting.buy_and_hold(data, config=bt.BacktestConfig(
        initial_cash=1000., trading_constraint_mode=bt.TradingConstraintMode.CASH_ONLY))
    assert constrained.equity_curve == [1000.] * 3 and constrained.num_rejections == 1
    with pytest.raises(ValueError):
        plotting.buy_and_hold(data, weights={"AAPL": -1.})
    with pytest.raises(ValueError):
        plotting.buy_and_hold(data, weights={"AAPL": .5})
    with pytest.raises(ValueError):
        plotting.buy_and_hold(data, weights={"OTHER": 1.})


def test_single_bar_has_no_annual_return_and_no_unexecuted_benchmark_gain():
    data = bt.HistoricalMarketData(["2024-01-01"], ["AAPL"], [100.], [100.], [100.], [100.], [1.])
    result = plotting.buy_and_hold(data)
    assert result.metrics.annual_return is None and not result.fills
    assert plotting.performance(result).tables[0].get_celld()[2, 0].get_text().get_text() == "—"
    assert len(plotting.prices(result, data).collections) >= 1
