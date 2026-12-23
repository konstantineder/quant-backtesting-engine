"""Importable, spawn-safe strategies used only by process integration tests."""
import os
from pathlib import Path
import time

import backtesting as bt
from python_strategies import PythonMeanReversionStrategy, PythonSmaCrossoverStrategy


def mean(**kwargs):
    return PythonMeanReversionStrategy(**kwargs)


def sma(**kwargs):
    return PythonSmaCrossoverStrategy(**kwargs)


def bad_constructor():
    raise ValueError("bad constructor")


def not_strategy():
    return object()


def fatal_memory():
    raise MemoryError("worker allocation failure")


def crash():
    os._exit(17)


class CounterStrategy:
    def __init__(self):
        self.calls = 0

    def on_bar(self, context):
        if self.calls != context.bar_index:
            raise AssertionError("strategy state leaked between candidates")
        self.calls += 1
        return bt.TargetWeights([.5] + [0.] * (context.num_instruments - 1)) if context.bar_index == 0 else None


class ErrorStrategy:
    def on_bar(self, context):
        raise ValueError("callback execution failed")


class RendezvousStrategy(CounterStrategy):
    def __init__(self, directory):
        super().__init__()
        self.directory = Path(directory)

    def on_bar(self, context):
        if context.bar_index == 0:
            (self.directory / f"{os.getpid()}.ready").touch()
            deadline = time.monotonic() + 10
            while len(list(self.directory.glob("*.ready"))) < 2:
                if time.monotonic() > deadline:
                    raise RuntimeError("second process did not reach rendezvous")
                time.sleep(.005)
        return super().on_bar(context)


class OrderedStrategy(CounterStrategy):
    def __init__(self, directory, slow):
        super().__init__()
        self.directory = Path(directory)
        self.slow = slow

    def on_bar(self, context):
        marker = self.directory / "fast.done"
        if self.slow and context.bar_index == 0:
            deadline = time.monotonic() + 10
            while not marker.exists():
                if time.monotonic() > deadline:
                    raise RuntimeError("fast process did not finish its bars")
                time.sleep(.005)
        if not self.slow and context.bar_index == 15:
            marker.touch()
        return super().on_bar(context)


class CrashWithPeerStrategy(RendezvousStrategy):
    def __init__(self, directory, crash):
        super().__init__(directory)
        self.crash = crash

    def on_bar(self, context):
        decision = super().on_bar(context)
        if context.bar_index == 0:
            if self.crash:
                os._exit(23)
            # The peer may complete before the parent observes the fatal exit.
            # Both idle and executing pool workers must still be reaped.
        return decision
