#pragma once

#include "strategy/strategy.hpp"

#include <cstddef>
#include <optional>

// Long-only SMA crossover: holds the instrument with full weight while the
// short moving average is above the long one, and stays flat otherwise.
//
// Contract: an instance processes bars in strictly ascending time order, at
// most once per bar. Engine decisions use settled positions and pending orders.
// Market-only diagnostics suppress repeated signals with local emission state.
class SmaCrossoverStrategy {
public:
    SmaCrossoverStrategy(
        std::size_t instrument_index,
        std::size_t short_window,
        std::size_t long_window
    );

    // Emits complete targets when the signal requires an entry or exit.
    // Warmup and positions/orders already matching the signal return nullopt.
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
    // Market-only diagnostics have no execution state; suppress repeated signals.
    std::optional<bool> previous_signal_;
};
