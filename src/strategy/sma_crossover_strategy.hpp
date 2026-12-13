#pragma once

#include "strategy/strategy.hpp"
#include "strategy/indicators/sma.hpp"

#include <cstddef>
#include <optional>

// Long-only SMA crossover: holds the instrument with full weight while the
// short moving average is above the long one, and stays flat otherwise.
//
// Contract: an instance processes bars in strictly ascending time order, at
// most once per bar. Engine decisions use settled positions and pending orders.
// Market-only diagnostics suppress repeated signals with local emission state.
class StatefulSmaCrossoverStrategy {
public:
    StatefulSmaCrossoverStrategy(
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
    StatefulSmaCrossoverStrategy freshInstance() const;

    std::size_t instrumentIndex() const noexcept {
        return instrument_index_;
    }

    std::size_t shortWindow() const noexcept {
        return short_sma_.window();
    }

    std::size_t longWindow() const noexcept {
        return long_sma_.window();
    }

private:
    std::size_t instrument_index_;
    indicators::SMA short_sma_;
    indicators::SMA long_sma_;
    std::optional<std::size_t> last_bar_index_;
    // Market-only diagnostics have no execution state; suppress repeated signals.
    std::optional<bool> previous_signal_;
};

class StatelessSmaCrossoverStrategy {
public:
    StatelessSmaCrossoverStrategy(
        std::size_t instrument_index,
        std::size_t short_window,
        std::size_t long_window
    );

    [[nodiscard]]
    StrategyDecision onBar(const StrategyContext& context);

    [[nodiscard]]
    StatelessSmaCrossoverStrategy freshInstance() const;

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
    std::size_t instrument_index_;
    std::size_t short_window_;
    std::size_t long_window_;
    std::optional<bool> previous_signal_;
};

// Preserve the historical random-access strategy API. The streaming variant
// is explicit and requires one call per consecutive bar, starting at bar zero.
using SmaCrossoverStrategy = StatelessSmaCrossoverStrategy;
