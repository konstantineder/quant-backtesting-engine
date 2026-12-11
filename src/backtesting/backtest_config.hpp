#pragma once

#include "common/constants.hpp"
#include "common/enums.hpp"
#include "financing/financing_config.hpp"

// What a run needs beyond the strategy, the universe and the market data.
//
// `bars_per_year` is not a property of the data but a statement about how
// to read it: it is the annualization factor for volatility and Sharpe, so
// a run over hourly bars must say so here or its risk figures come out
// scaled by the wrong square root. It lives next to the cash because both
// are decisions about the run, not about the market.
struct BacktestConfig {
    double initial_cash = 100'000.0;
    double bars_per_year = TRADING_DAYS_PER_YEAR;
    // CASH_ONLY assumes immediate settlement and does not reserve open orders.
    TradingConstraintMode trading_constraint_mode = TradingConstraintMode::UNRESTRICTED;
    FinancingConfig financing;
    bool record_signals = true;
};
