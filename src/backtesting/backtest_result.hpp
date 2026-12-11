#pragma once

#include "analytics/performance_metrics.hpp"
#include "analytics/performance_risk.hpp"
#include "analytics/trading_activity.hpp"
#include "common/types.hpp"
#include "execution/execution_log.hpp"
#include "analytics/account_valuation.hpp"
#include "order/order_rejection.hpp"
#include "strategy/strategy_signal.hpp"
#include "account/account_event_log.hpp"

#include <cstddef>
#include <span>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>

// Everything a finished backtest hands back.
//
// The equity curve and the dates are parallel arrays, one entry per
// processed bar; `execution_log` holds every fill in execution order, which
// together with `account_event_log` makes the run replayable into a fresh
// Account (events precede fills within a bar); `final_valuation` is the
// mark-to-market of the last bar. Engine-produced risk snapshots are aligned
// with dates/equity at each close. Legacy manually constructed results may
// omit the risk/activity histories. Risk snapshots include concentration. Activity entries contain executed notionals
// for each bar, normalized by previous-close equity (initial cash on bar 0).
//
// A plain value type: a worker fills one of these and moves it out, so
// nothing here is shared between parallel backtests.
class BacktestResult {
public:
    BacktestResult() = default;

    BacktestResult(
        std::vector<Date> dates,
        std::vector<double> equity_curve,
        ExecutionLog execution_log,
        AccountValuation final_valuation,
        double bars_per_year = TRADING_DAYS_PER_YEAR,
        std::vector<OrderRejection> rejections = {},
        AccountEventLog account_event_log = {},
        std::vector<PortfolioRisk> risk_history = {},
        std::vector<TradingActivitySnapshot> trading_activity_history = {},
        std::vector<StrategySignal> signals = {},
        std::vector<std::string> instruments = {},
        bool signals_recorded = false
    ): dates_(std::move(dates)),
       equity_curve_(std::move(equity_curve)),
       execution_log_(std::move(execution_log)),
       final_valuation_(final_valuation),
       rejections_(std::move(rejections)),
       account_event_log_(std::move(account_event_log)),
       risk_history_(std::move(risk_history)),
       trading_activity_history_(std::move(trading_activity_history)),
       signals_(std::move(signals)), instruments_(std::move(instruments)),
       signals_recorded_(signals_recorded), bars_per_year_(bars_per_year) {
        if (dates_.size() != equity_curve_.size()) {
            throw std::invalid_argument(
                "Dates and equity curve must have the same length"
            );
        }

        if (!risk_history_.empty() && risk_history_.size() != equity_curve_.size()) {
            throw std::invalid_argument(
                "Risk history and equity curve must have the same length"
            );
        }

        if (!trading_activity_history_.empty() &&
            trading_activity_history_.size() != equity_curve_.size()) {
            throw std::invalid_argument(
                "Trading activity history and equity curve must have the same length"
            );
        }

        metrics_ = computePerformanceMetrics(
            equity_curve_, bars_per_year
        );
    }

    std::span<const Date> dates() const noexcept { return dates_; }
    std::span<const StrategySignal> signals() const noexcept { return signals_; }
    std::span<const std::string> instruments() const noexcept { return instruments_; }
    bool signalsRecorded() const noexcept { return signals_recorded_; }
    double barsPerYear() const noexcept { return bars_per_year_; }

    std::span<const double> equityCurve() const noexcept {
        return equity_curve_;
    }

    std::span<const PortfolioRisk> riskHistory() const noexcept {
        return risk_history_;
    }

    std::span<const TradingActivitySnapshot> tradingActivityHistory() const noexcept {
        return trading_activity_history_;
    }

    std::span<const Fill> fills() const noexcept {
        return execution_log_.fills();
    }

    std::span<const OrderRejection> rejections() const noexcept {
        return rejections_;
    }

    const AccountEventLog& accountEventLog() const noexcept { return account_event_log_; }

    const ExecutionLog& executionLog() const noexcept {
        return execution_log_;
    }

    const AccountValuation& finalValuation() const noexcept {
        return final_valuation_;
    }

    const PerformanceMetrics& metrics() const noexcept {
        return metrics_;
    }

    std::size_t numBars() const noexcept {
        return equity_curve_.size();
    }

private:
    std::vector<Date> dates_;
    std::vector<double> equity_curve_;
    ExecutionLog execution_log_;
    AccountValuation final_valuation_{};
    std::vector<OrderRejection> rejections_;
    AccountEventLog account_event_log_;
    std::vector<PortfolioRisk> risk_history_;
    std::vector<TradingActivitySnapshot> trading_activity_history_;
    PerformanceMetrics metrics_{};
    std::vector<StrategySignal> signals_;
    std::vector<std::string> instruments_;
    bool signals_recorded_ = false;
    double bars_per_year_ = TRADING_DAYS_PER_YEAR;
};
