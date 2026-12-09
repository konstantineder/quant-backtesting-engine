#pragma once

#include "strategy/strategy.hpp"

#include <cstddef>
#include <optional>

// Standalone native strategy, like SmaCrossoverStrategy: calculate statistics
// directly from StrategyContext history, with no graph, DSL or graph runtime.
// Calls must process bars in ascending order, at most once per bar.
class MeanReversionStrategy {
public:
    MeanReversionStrategy(
        std::size_t instrument_index, std::size_t window = 20,
        double entry = 2.0, double exit = 0.5
    );

    // Population z-score. Warm-up, zero variance and the region between entry
    // and exit bands HOLD. Emits full target weights on changes, including
    // FLATTEN and direct long/short reversals.
    [[nodiscard]] StrategyDecision onBar(const StrategyContext& context);
    [[nodiscard]] MeanReversionStrategy freshInstance() const;

    [[nodiscard]] std::size_t instrumentIndex() const noexcept;
    [[nodiscard]] std::size_t window() const noexcept;
    [[nodiscard]] double entry() const noexcept;
    [[nodiscard]] double exit() const noexcept;

private:
    [[nodiscard]] std::optional<double> computeZScore(const StrategyContext& context) const;

    std::size_t instrument_index_;
    std::size_t window_;
    double entry_;
    double exit_;
    std::optional<double> previous_target_;
};
