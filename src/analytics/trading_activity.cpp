#include "analytics/trading_activity.hpp"

#include <cmath>
#include <stdexcept>

TradingActivitySnapshot computeTradingActivity(
    std::span<const Fill> fills,
    std::span<const InstrumentTradingSpec> specs,
    double reference_equity
) {
    if (!std::isfinite(reference_equity)) {
        throw std::invalid_argument("Reference equity must be finite");
    }

    TradingActivitySnapshot result;
    for (const Fill& fill : fills) {
        const auto slot = fill.instrument().value();
        if (slot >= specs.size()) {
            throw std::out_of_range("Fill instrument has no trading specification");
        }
        const double notional =
            fill.absQuantity() * fill.price() * specs[slot].contractMultiplier();
        if (!std::isfinite(notional)) {
            throw std::overflow_error("Traded notional cannot be represented");
        }
        double& side = fill.quantity() > 0 ? result.buy_notional : result.sell_notional;
        side += notional;
        if (!std::isfinite(side)) {
            throw std::overflow_error("Traded notional aggregate cannot be represented");
        }
    }

    result.gross_traded_notional = result.buy_notional + result.sell_notional;
    if (!std::isfinite(result.gross_traded_notional)) {
        throw std::overflow_error("Gross traded notional cannot be represented");
    }
    if (reference_equity > 0) {
        result.turnover = result.gross_traded_notional / reference_equity;
        if (!std::isfinite(*result.turnover)) {
            throw std::overflow_error("Turnover cannot be represented");
        }
    }
    return result;
}
