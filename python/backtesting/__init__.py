"""Standalone native strategies and symbolic graphs with C++ execution.

The initial Python execution API supports equity universes, next-bar market
execution, proportional commission/slippage and unrestricted/cash-only admission.
Backtests run through the native BacktestEngine with explicit configuration,
universe and execution model; custom Python execution callbacks are not exposed.
"""
from ._backtesting import (
    AccountEvent, AccountEventLog, AccountEventType, AccountValuation, BacktestResult,
    BacktestConfig, BacktestEngine, FinancingConfig, DividendPayment, ExecutionModel,
    InstrumentRegistry, InstrumentUniverse, GraphStrategy,
    CompiledStrategy, EmissionMode, ExecutionLog, Expression, OrderRejection,
    OrderRejectionReason, OrderSide, PortfolioRisk, TradingActivitySnapshot,
    Fill, GraphBuilder, HistoricalMarketData, MeanReversionStrategy,
    SmaCrossoverStrategy, PerformanceMetrics, TargetKind,
    TradingConstraintMode, lag, returns, rolling_std, sma, where,
)

__all__ = ["BacktestConfig", "BacktestEngine", "FinancingConfig", "DividendPayment",
           "ExecutionModel", "InstrumentRegistry", "InstrumentUniverse", "GraphStrategy", "AccountEvent", "AccountEventLog", "AccountEventType", "ExecutionLog",
           "OrderRejection", "OrderRejectionReason", "OrderSide", "PortfolioRisk",
           "TradingActivitySnapshot", "AccountValuation", "BacktestResult", "CompiledStrategy", "EmissionMode",
           "Expression", "Fill", "GraphBuilder", "HistoricalMarketData",
           "MeanReversionStrategy", "SmaCrossoverStrategy", "PerformanceMetrics",
           "TargetKind", "TradingConstraintMode", "lag", "returns",
           "rolling_std", "sma", "where"]
