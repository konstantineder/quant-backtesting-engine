"""Python graph equivalent of the standalone native SmaCrossoverStrategy."""
import backtesting as bt


def sma_crossover(
    instrument="AAPL", 
    short_window=5, 
    long_window=20, 
    universe: bt.InstrumentUniverse | None = None
) -> bt.GraphStrategy:
    if not 0 < short_window < long_window:
        raise ValueError("Requires 0 < short_window < long_window")
    
    if universe is None:
        registry = bt.InstrumentRegistry([instrument])
        universe = bt.InstrumentUniverse([instrument], registry)
        
    graph = bt.GraphBuilder()
    price = graph.close(instrument)
    invested = price.sma(short_window) > price.sma(long_window)
    graph.set_output({instrument: bt.where(invested, 1.0, 0.0)})
    return graph.compile(universe)
