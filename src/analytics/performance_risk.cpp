#include "analytics/performance_risk.hpp"
#include <cmath>
#include <stdexcept>

PortfolioRiskSnapshot computePortfolioRisk(
    const AccountValuation& valuation
) {
    if (!std::isfinite(valuation.long_market_value) ||
        !std::isfinite(valuation.short_market_value) ||
        !std::isfinite(valuation.equity) ||
        valuation.long_market_value < 0.0 ||
        valuation.short_market_value < 0.0) {
        throw std::invalid_argument("Invalid portfolio valuation.");
    }

    PortfolioRiskSnapshot risk_snapshot;
    risk_snapshot.long_exposure = valuation.long_market_value;
    risk_snapshot.short_exposure = valuation.short_market_value;
    risk_snapshot.gross_exposure = risk_snapshot.long_exposure + risk_snapshot.short_exposure;
    risk_snapshot.net_exposure = risk_snapshot.long_exposure - risk_snapshot.short_exposure;

    if (valuation.equity > 0.0) {
        risk_snapshot.gross_leverage = risk_snapshot.gross_exposure / valuation.equity;
        risk_snapshot.net_exposure_ratio = risk_snapshot.net_exposure / valuation.equity;

        if (!std::isfinite(*risk_snapshot.gross_leverage) ||
            !std::isfinite(*risk_snapshot.net_exposure_ratio)) {
            throw std::overflow_error("Risk ratios cannot be represented.");
        }
    }

    if (!std::isfinite(risk_snapshot.long_exposure) ||
        !std::isfinite(risk_snapshot.short_exposure) ||
        !std::isfinite(risk_snapshot.gross_exposure) ||
        !std::isfinite(risk_snapshot.net_exposure)
    ) {
        throw std::overflow_error("Exposure values need to be finite.");
    }

    return risk_snapshot;
}