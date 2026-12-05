#include "analytics/portfolio_concentration.hpp"
#include <cmath>
#include <stdexcept>
#include <cstddef>
#include <optional>
#include <span>
#include <algorithm>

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