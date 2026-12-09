"""Standalone native strategies and symbolic graphs with C++ execution.

The initial Python execution API supports equity universes, next-bar market
execution, proportional commission/slippage and unrestricted/cash-only admission.
It does not expose financing schedules or custom Python execution callbacks.
"""
from ._backtesting import (
    AccountEvent, AccountEventLog, AccountEventType, AccountValuation, BacktestResult,
    CompiledStrategy, EmissionMode, ExecutionLog, Expression, OrderRejection,
    OrderRejectionReason, OrderSide, PortfolioRisk, TradingActivitySnapshot,
    Fill, GraphBuilder, HistoricalMarketData, MeanReversionStrategy,
    SmaCrossoverStrategy, PerformanceMetrics, TargetKind,
    TradingConstraintMode, lag, returns, rolling_std, sma, where,
)

__all__ = ["AccountEvent", "AccountEventLog", "AccountEventType", "ExecutionLog",
           "OrderRejection", "OrderRejectionReason", "OrderSide", "PortfolioRisk",
           "TradingActivitySnapshot", "AccountValuation", "BacktestResult", "CompiledStrategy", "EmissionMode",
           "Expression", "Fill", "GraphBuilder", "HistoricalMarketData",
           "MeanReversionStrategy", "SmaCrossoverStrategy", "PerformanceMetrics",
           "TargetKind", "TradingConstraintMode", "lag", "returns",
           "rolling_std", "sma", "where"]
