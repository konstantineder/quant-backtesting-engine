#include "analytics/performance_risk.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

PortfolioRisk computePortfolioRisk(
    const AccountValuation& valuation,
    std::span<const double> position_market_values
) {
    if (!std::isfinite(valuation.long_market_value) ||
        !std::isfinite(valuation.short_market_value) ||
        !std::isfinite(valuation.equity) ||
        valuation.long_market_value < 0.0 ||
        valuation.short_market_value < 0.0) {
        throw std::invalid_argument("Invalid portfolio valuation.");
    }

    PortfolioRisk risk_snapshot;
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

    computePortfolioConcentration(position_market_values, risk_snapshot);
    return risk_snapshot;
}

void computePortfolioConcentration(
    std::span<const double> position_market_values,
    PortfolioRisk& snapshot
) {
    std::optional<double> largest_share;
    std::optional<double> herfindahl_index;
    double total_market_value = 0.0;
    std::size_t nonzero_positions = 0;
    double herfindahl = 0.0;

    for (const auto& market_value : position_market_values) {
        if (market_value != 0.0) {
            if(!std::isfinite(market_value)) {
                throw std::invalid_argument("Position market value is not finite");
            }
            nonzero_positions++;
            total_market_value += std::abs(market_value);
        }
    }

    if (!std::isfinite(total_market_value)) {
        throw std::overflow_error("Gross market value is not finite.");
    }

    for (const auto& market_value : position_market_values) {
        if (market_value != 0.0) {
            double share = std::abs(market_value) / total_market_value;
            herfindahl += share * share;
        }
    }

    if (total_market_value > 0.0) {
        double largest_position = *std::max_element(
            position_market_values.begin(),
            position_market_values.end(),
            [](double a, double b) { return std::abs(a) < std::abs(b); }
        );

        auto largest_position_share = std::abs(largest_position) / total_market_value;
        if (!std::isfinite(largest_position_share)) {
            throw std::overflow_error("Largest position share is not finite");
        }
        largest_share = largest_position_share;
        if (!std::isfinite(herfindahl)) {
            throw std::overflow_error("Herfindahl index is not finite");
        }
        herfindahl_index = herfindahl;
    }
    snapshot.nonzero_market_value_positions = nonzero_positions;

    snapshot.largest_position_share = largest_share;
    snapshot.herfindahl_index = herfindahl_index;
}
