"""Native backtesting engine with a typed Python API and optional plotting.

The initial Python execution API supports equity universes, next-bar market
execution, proportional commission/slippage and unrestricted/cash-only admission.
Backtests run through the native BacktestEngine with explicit configuration,
universe and execution model. Objects with on_bar support Python signal callbacks;
execution models remain native.
"""
from ._backtesting import (
    AccountEvent, AccountEventLog, AccountEventType, AccountValuation, BacktestResult,
    BacktestConfig, BacktestEngine, FinancingConfig, DividendPayment, ExecutionModel,
    InstrumentRegistry, InstrumentUniverse, GraphStrategy,
    CompiledStrategy, EmissionMode, ExecutionLog, Expression, OrderRejection,
    OrderRejectionReason, OrderSide, PortfolioRisk, TradingActivitySnapshot,
    Fill, GraphBuilder, HistoricalMarketData, MeanReversionStrategy,
    SmaCrossoverStrategy, StatefulSmaCrossoverStrategy, StatelessSmaCrossoverStrategy, PerformanceMetrics, TargetKind,
    TradingConstraintMode, lag, returns, rolling_std, sma, ema, where,
    StrategyContext, TargetWeights, TargetQuantities, Bar, StrategySignal,
)
from . import indicators as indicators
from .types import Strategy as Strategy
from .types import StrategyCallback as StrategyCallback

__all__ = ["indicators", "StatefulSmaCrossoverStrategy", "StatelessSmaCrossoverStrategy", "Strategy", "StrategyCallback", "StrategyContext", "TargetWeights", "TargetQuantities", "Bar", "StrategySignal", "BacktestConfig", "BacktestEngine", "FinancingConfig", "DividendPayment",
           "ExecutionModel", "InstrumentRegistry", "InstrumentUniverse", "GraphStrategy", "AccountEvent", "AccountEventLog", "AccountEventType", "ExecutionLog",
           "OrderRejection", "OrderRejectionReason", "OrderSide", "PortfolioRisk",
           "TradingActivitySnapshot", "AccountValuation", "BacktestResult", "CompiledStrategy", "EmissionMode",
           "Expression", "Fill", "GraphBuilder", "HistoricalMarketData",
           "MeanReversionStrategy", "SmaCrossoverStrategy", "PerformanceMetrics",
           "TargetKind", "TradingConstraintMode", "lag", "returns",
           "rolling_std", "sma", "ema", "where"]
