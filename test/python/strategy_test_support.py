"""Signal assertions read the engine's recorded decisions, without replaying trades."""
import backtesting as bt


def recorded_signals(result):
    signals = [None] * result.num_bars
    for signal in result.signals:
        signals[signal.bar_index] = signal.targets
    return signals


def run_signals(strategy, data):
    universe = bt.InstrumentUniverse(data.instruments, bt.InstrumentRegistry(data.instruments))
    if hasattr(strategy, "fresh_instance"):
        strategy = strategy.fresh_instance()
    return recorded_signals(bt.BacktestEngine().run(strategy, universe, data))
