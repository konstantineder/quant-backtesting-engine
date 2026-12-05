#pragma once

#include "execution/fill.hpp"
#include "instrument/instrument_trading_spec.hpp"

#include <optional>
#include <span>

struct TradingActivitySnapshot {
    double buy_notional = 0.0;
    double sell_notional = 0.0;
    double gross_traded_notional = 0.0;
    std::optional<double> turnover;
};

// All fills belong to the caller's reporting interval. Specs use dense
// InstrumentIndex order. Two-sided turnover counts both buys and sells,
// without halving; commission and account events are excluded. Execution
// prices already include slippage. Nonpositive equity leaves turnover empty.
[[nodiscard]]
TradingActivitySnapshot computeTradingActivity(
    std::span<const Fill> fills,
    std::span<const InstrumentTradingSpec> specs,
    double reference_equity
);
