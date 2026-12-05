#pragma once

#include "analytics/account_valuation.hpp"

#include <cstddef>
#include <optional>
#include <span>

struct PortfolioRisk {
    // Exposure metrics
    double long_exposure = 0.0;
    double short_exposure = 0.0;
    double gross_exposure = 0.0;
    double net_exposure = 0.0;

    std::optional<double> gross_leverage;
    std::optional<double> net_exposure_ratio;

    // Concentration metrics
    std::size_t nonzero_market_value_positions = 0;
    std::optional<double> largest_position_share;
    std::optional<double> herfindahl_index;
};

[[nodiscard]]
PortfolioRisk computePortfolioRisk(
    const AccountValuation& valuation,
    std::span<const double> position_market_values
);

// Updates only concentration fields. On failure the snapshot is unchanged.
void computePortfolioConcentration(
    std::span<const double> position_market_values,
    PortfolioRisk& snapshot
);
