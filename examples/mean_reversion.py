"""A Python-defined indicator and strategy; execution stays entirely in C++."""
import math
import backtesting as bt


def zscore(price, window=20, ddof=0):
    """Raw composition: a valid zero standard deviation throws at evaluation."""
    return (price - price.sma(window)) / price.rolling_std(window, ddof=ddof)


def mean_reversion(instrument="AAPL", window=20, entry=2.0, exit=0.5, universe: bt.InstrumentUniverse | None = None):
    if window < 2 or not (math.isfinite(entry) and math.isfinite(exit) and entry > exit >= 0):
        raise ValueError("Requires window >= 2 and finite entry > exit >= 0")

    if universe is None:
        registry = bt.InstrumentRegistry([instrument])
        universe = bt.InstrumentUniverse([instrument], registry)

    graph = bt.GraphBuilder()
    price = graph.close(instrument)
    mean = price.sma(window)
    volatility = price.rolling_std(window)
    usable = volatility > 0.0
    # An emit_when condition alone cannot protect an eagerly evaluated divide.
    denominator = bt.where(usable, volatility, 1.0)
    z = (price - mean) / denominator
    buy = z < -entry
    sell = z > entry
    flatten = (z >= -exit) & (z <= exit)
    weight = bt.where(buy, 1.0, bt.where(sell, -1.0, 0.0))
    graph.set_output({instrument: weight}, emit_when=usable & (buy | sell | flatten))
    return graph.compile(universe)
