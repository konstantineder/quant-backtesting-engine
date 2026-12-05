#pragma once

#include "strategy/strategy.hpp"

#include <cstddef>
#include <optional>

// Long-only SMA crossover: holds the instrument with full weight while the
// short moving average is above the long one, and stays flat otherwise.
//
// Contract: an instance processes bars in strictly ascending time order, at
// most once per bar. A new backtest uses a fresh instance -- replaying a bar
// or stepping back in history yields undefined signals, because the strategy
// only reports target weights when its position changes.
class SmaCrossoverStrategy {
public:
    SmaCrossoverStrategy(
        std::size_t instrument_index,
        std::size_t short_window,
        std::size_t long_window
    );

    // Emits complete target weights on the first valid bar and each switch
    // between long and cash. Warmup and unchanged signals return nullopt.
    [[nodiscard]]
    StrategyDecision onBar(const StrategyContext& context);

    // Configuration-only reconstruction for an independent run. Ordinary
    // value copying preserves the current signal state instead.
    [[nodiscard]]
    SmaCrossoverStrategy freshInstance() const;

    std::size_t instrumentIndex() const noexcept {
        return instrument_index_;
    }

    std::size_t shortWindow() const noexcept {
        return short_window_;
    }

    std::size_t longWindow() const noexcept {
        return long_window_;
    }

private:
    double computeSma(
        std::size_t window,
        const StrategyContext& context
    ) const;

    std::size_t instrument_index_;
    std::size_t short_window_;
    std::size_t long_window_;

    // Empty until the first valid bar; then true for long, false for cash.
    std::optional<bool> previous_signal_;
};
