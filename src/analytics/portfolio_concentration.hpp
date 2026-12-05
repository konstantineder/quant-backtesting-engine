#pragma once

#include "analytics/performance_risk.hpp"

#include <span>

// Updates only the three concentration fields, leaving exposure/leverage intact.
// A failed calculation leaves the supplied snapshot unchanged.
void computePortfolioConcentration(
    std::span<const double> position_market_values,
    PortfolioRisk& snapshot
);
