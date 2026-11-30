#pragma once

#include "analytics/account_valuation.hpp"

#include <optional>

struct PortfolioRiskSnapshot {
    double long_exposure = 0.0;
    double short_exposure = 0.0;
    double gross_exposure = 0.0;
    double net_exposure = 0.0;

    std::optional<double> gross_leverage;
    std::optional<double> net_exposure_ratio;
};

PortfolioRiskSnapshot computePortfolioRisk(
    const AccountValuation& valuation
);