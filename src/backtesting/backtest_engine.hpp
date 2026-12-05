#pragma once

#include "backtesting/backtest_config.hpp"
#include "backtesting/backtest_result.hpp"
#include "market_data/historical_market_data.hpp"
#include "strategy/strategy_policy.hpp"
#include "instrument/instrument_universe.hpp"
#include "execution/execution_policy.hpp"
#include "execution/execution_model.hpp"

// Drives one backtest: walks the bars, lets the strategy decide, turns its
// decisions into orders and executes them.
//
// WHAT ONE BAR LOOKS LIKE, and why in this order:
//
//   before open    0. settle financing/dividend events on carried balances
//   at the open    1. produce execution candidates for working orders
//                  2. admit candidates sequentially, record rejections, then
//                     settle accepted fills into the Account and the book, and
//                     record them in the ExecutionLog
//                  3. drop filled, cancelled and rejected orders
//   at the close   4. price the universe
//                  5. mark the Account to market
//                  6. ask the strategy for a target
//                  7. reconcile that target into cancellations and new
//                     orders, and apply them to the book
//                  8. record the bar's date and equity
//
// The split is the whole point. A strategy sees a bar's close in step 6,
// and the orders it asks for in step 7 are submitted stamped with that bar
// -- so the ExecutionModel cannot fill them before the NEXT bar's open.
// Decision and execution are therefore separated by a price the strategy
// had not seen when it decided, which is what keeps the run free of
// look-ahead bias. Collapsing any of this into one step would silently
// reintroduce it.
//
// Equity is recorded from step 5, before the bar's new orders exist:
// submitting an order moves no cash, so the figure is unaffected, and
// taking it there keeps one equity value per bar regardless of whether the
// strategy traded.
//
// STATELESSNESS: every run builds its own Account, PendingOrderBook,
// OrderGenerator and ExecutionLog, so the same engine can serve one run
// after another and two runs over the same inputs produce the same result.
// The strategy is caller-owned and passed by reference without copying or
// automatic reset. Each independent run needs a fresh instance; SMA provides
// freshInstance() to reconstruct configuration without its signal state.
//
// PRICES: unit prices come from the market data's close column. That is
// exactly right for cash instruments and NOT right for anything whose
// value has to be modelled -- an option's close in a data file is not what
// the PricingEngine would say. Valuing those needs the pricer path that
// AccountValuator::priceUniverse already provides, which is a later
// extension and the reason prices are computed in one place below.
//
// LIMITATION, worth knowing before reading a result: PerformanceMetrics
// requires a strictly positive equity curve, and BacktestResult computes
// them in its constructor. A run that wipes the account out therefore
// throws instead of handing back a result that could be inspected -- the
// one case where a completed simulation yields nothing. Separating "the
// simulation ran" from "the metrics are defined" is a risk-management
// concern and deliberately not solved here.
//
// Exception safety: anything thrown mid-run propagates and the partial run
// is discarded. Every piece of state it touches is local to run(), so
// nothing inconsistent escapes; a strategy that mutated itself before the
// throw is not rolled back.
class BacktestEngine {
public:
    explicit BacktestEngine(BacktestConfig config);

    template<StrategyPolicy S, ExecutionPolicy E = ExecutionModel<>>
    BacktestResult run(
        S& strategy,
        const InstrumentUniverse& universe,
        const HistoricalMarketData& market_data,
        const E& execution_model = E{}
    ) const;

    const BacktestConfig& config() const noexcept { return config_; }

private:
    BacktestConfig config_;
};

#include "backtesting/backtest_engine.tpp"
