#pragma once

#include "account/account.hpp"
#include "strategy/strategy_context.hpp"
#include "execution/execution_model.hpp"
#include "execution/execution_log.hpp"
#include "execution/fill.hpp"
#include "execution/trading_constraint_model.hpp"
#include "financing/financing_model.hpp"
#include "order/order_generator.hpp"
#include "order/order_instruction.hpp"
#include "order/pending_order_book.hpp"
#include "analytics/account_valuation.hpp"
#include "analytics/account_valuator.hpp"
#include "analytics/performance_risk.hpp"
#include "analytics/trading_activity.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

// Definition of the BacktestEngine::run template. Included at the end of
// backtest_engine.hpp -- never compiled on its own and never included
// directly. The non-template members are in backtest_engine.cpp, because
// a copy of those in every including translation unit would be a
// duplicate symbol at link time.

namespace {

// Close prices for every slot of the bar, in InstrumentIndex order --
// the layout AccountValuator and OrderGenerator both expect. Internal
// linkage, so each translation unit gets its own harmless copy.
void priceUniverseFromCloses(
    const HistoricalMarketData& market_data,
    std::size_t bar,
    std::vector<double>& unit_prices
) {
    for (std::size_t slot = 0; slot < unit_prices.size(); ++slot) {
        unit_prices[slot] = market_data.close(bar, slot);
    }
}

} // namespace

template<StrategyPolicy S, ExecutionPolicy E>
BacktestResult BacktestEngine::run(
    S& strategy,
    const InstrumentUniverse& universe,
    const HistoricalMarketData& market_data,
    const E& execution_model
) const {
    // FR-01. Slot order IS column order everywhere downstream -- an
    // InstrumentIndex indexes the market data directly -- so a mismatch
    // would silently price one instrument with another's quotes. Checked
    // once, here, rather than guessed at per bar.
    universe.validateAlignment(market_data.instrumentIds());

    // At least one bar is guaranteed: HistoricalMarketData rejects an
    // empty date vector at construction. That matters here because the
    // valuation returned below is the one the last bar produced -- with no
    // bars at all it would be a default-constructed zero, which would
    // claim an empty account that in fact holds initial_cash.
    const std::size_t num_bars = market_data.numDates();
    const std::size_t slots = universe.size();

    // FR-02, FR-03: everything below is per-run state.
    // Resolve multipliers once for accounting and trade analytics.
    const auto trading_specs = makeTradingSpecs(universe);
    Account account{config_.initial_cash, trading_specs};
    PendingOrderBook pending_orders{universe};
    OrderGenerator order_generator;
    const AccountValuator valuator;
    const TradingConstraintModel constraints{config_.trading_constraint_mode};
    std::vector<OrderRejection> rejections;
    const FinancingModel financing{config_.financing};
    financing.validateSchedule(universe, market_data);
    AccountEventLog account_event_log;

    ExecutionLog execution_log;
    std::vector<StrategySignal> signals;
    execution_log.reserve(num_bars);

    std::vector<Date> dates;
    std::vector<double> equity_curve;
    std::vector<PortfolioRisk> risk_history;
    std::vector<TradingActivitySnapshot> trading_activity_history;
    dates.reserve(num_bars);
    equity_curve.reserve(num_bars);
    risk_history.reserve(num_bars);
    trading_activity_history.reserve(num_bars);

    // Reuse the price buffer across bars to avoid reallocating a
    // universe-wide vector every bar. The loop as a whole is NOT
    // allocation-free: the fills and the plan are returned by value, and
    // the book, the log and the strategy may each allocate.
    std::vector<double> unit_prices(slots, 0.0);
    std::vector<double> position_market_values(slots, 0.0);

    AccountValuation valuation{};

    for (std::size_t bar = 0; bar < num_bars; ++bar) {
        // Freeze the denominator before this bar's financing, execution costs
        // and close-price changes. Activity uses accepted log entries only.
        const double reference_equity = equity_curve.empty()
            ? config_.initial_cash : equity_curve.back();
        const std::size_t first_fill = execution_log.size();

        // Carried positions/cash accrue before execution. No event is charged
        // before bar 0 or beyond the last bar. Dividends use carried holdings.
        for (const AccountEvent& event : financing.events(account, market_data, universe, bar)) {
            account.applyEvent(event);
            account_event_log.record(event);
        }

        // ------------------------------------------------- at the open --

        // Phase 1: produce candidates at the open. Admission below decides
        // which actually execute; rejected candidates never reach the fill log.
        const std::vector<Fill> fills = execution_model.execute(
            pending_orders, market_data, universe, bar
        );

        // Phase 2 (FR-05, FR-06). The book first: it re-validates the fill
        // against the order it belongs to -- direction, size, no overfill
        // -- so a fill the book rejects never reaches the Account's cash.
        // The log last, because it is meant to record what actually
        // happened; replaying fills AND account events in bar order reproduces
        // the Account, and an entry for a rejected fill would break that.
        for (const Fill& fill : fills) {
            // Validate the candidate before admission, so a malformed custom
            // policy cannot hide a wrong instrument, overfill or terminal order
            // behind an economic rejection. Only a small OrderState is copied.
            OrderState validated = pending_orders.get(fill.orderId());
            validated.applyFill(fill);
            if (const auto reason = constraints.check(account, fill)) {
                pending_orders.reject(fill.orderId());
                rejections.push_back(OrderRejection{
                    fill.orderId(), fill.instrument(), market_data.date(bar), bar, *reason
                });
                continue;
            }
            // Admission observes every preceding accepted fill's settlement.
            pending_orders.applyFill(fill);
            account.applyFill(fill);
            execution_log.record(fill);
        }

        trading_activity_history.push_back(computeTradingActivity(
            execution_log.fills().subspan(first_fill), trading_specs, reference_equity
        ));

        // Phase 3 (FR-07). Filled, cancelled and rejected orders are done with; the
        // book keeps only what is still working, so the generator in phase
        // 7 reconciles against live exposure alone. This invalidates every
        // reference into the book, which is why it happens between the
        // phases and never inside one.
        pending_orders.removeTerminal();

        // ------------------------------------------------ at the close --

        // Phase 4. Once per bar, shared by the valuation and the
        // generator, so a bar has exactly one set of prices.
        priceUniverseFromCloses(market_data, bar, unit_prices);

        // Phase 5 (FR-08).
        valuation = valuator.evaluateWithPrices(account, unit_prices, position_market_values);
        // Same close prices and settled account as the equity point. Working
        // orders are deliberately excluded until their quantities execute.
        risk_history.push_back(computePortfolioRisk(valuation, position_market_values));
        // Phase 6 (FR-09). StrategyContext exposes this bar and history
        // behind it, never a later one. nullopt means HOLD: preserve working
        // orders. A present decision carries a complete weight/quantity target,
        // including zero targets for FLATTEN. No output survives from a prior bar.
        if (auto decision = strategy.onBar(StrategyContext{market_data, bar, account, valuation, pending_orders})) {
            if (config_.record_signals) signals.push_back({bar, market_data.date(bar), *decision});

            // Phase 7 (FR-10). The generator reconciles the target against
            // the position AND what is still working, and returns every
            // cancellation before any submission -- the book rejects an
            // order that opposes live exposure, so applying the plan in
            // the order given is what makes a reversal possible at all.
            std::vector<OrderInstruction> plan =
                order_generator.generate(
                    *decision, account, unit_prices, pending_orders
                );

            // The plan is dead once applied, so each order is moved into
            // the book rather than copied.
            for (OrderInstruction& instruction : plan) {
                if (const auto* cancel =
                        std::get_if<CancelOrder>(&instruction)) {
                    pending_orders.cancel(cancel->id);
                } else {
                    // Stamped with THIS bar, which is what stops the
                    // ExecutionModel from filling it before the next open.
                    pending_orders.submit(
                        std::move(std::get<SubmitOrder>(instruction).order),
                        bar
                    );
                }
            }
        }

        // Phase 8 (FR-11). One point per bar, traded or not, so the curve
        // and the dates stay index-aligned with the market data.
        dates.push_back(market_data.date(bar));
        equity_curve.push_back(valuation.equity);
    }

    // FR-12.
    return BacktestResult{
        std::move(dates),
        std::move(equity_curve),
        std::move(execution_log),
        valuation,
        config_.bars_per_year,
        std::move(rejections),
        std::move(account_event_log),
        std::move(risk_history),
        std::move(trading_activity_history),
        std::move(signals), market_data.instrumentIds(), config_.record_signals
    };
}
