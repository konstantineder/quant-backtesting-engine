#include "strategy/sma_crossover_strategy.hpp"

#include <stdexcept>
#include <utility>

SmaCrossoverStrategy::SmaCrossoverStrategy(
    std::size_t instrument_index,
    std::size_t short_window,
    std::size_t long_window
): instrument_index_(instrument_index),
   short_window_(short_window),
   long_window_(long_window) {
    if (short_window_ == 0 || long_window_ == 0) {
        throw std::invalid_argument(
            "SMA windows must be positive"
        );
    }

    if (short_window_ >= long_window_) {
        throw std::invalid_argument(
            "short_window must be smaller than long_window"
        );
    }
}

SmaCrossoverStrategy SmaCrossoverStrategy::freshInstance() const {
    // Deliberately not a copy of *this: the new instance starts without signal
    // state so it emits target weights on its own first valid bar.
    return SmaCrossoverStrategy(
        instrument_index_,
        short_window_,
        long_window_
    );
}

double SmaCrossoverStrategy::computeSma(
    std::size_t window,
    const StrategyContext& context
) const {
    double sum_prices = 0.0;
    for (std::size_t lookback = 0; lookback < window; ++lookback) {
        sum_prices += context.close(instrument_index_, lookback);
    }

    return sum_prices / static_cast<double>(window);
}

StrategyDecision SmaCrossoverStrategy::onBar(const StrategyContext& context) {
    if (instrument_index_ >= context.numInstruments()) {
        throw std::out_of_range(
            "instrument_index out of range for market data"
        );
    }

    // The long SMA needs long_window_ bars including the current one;
    // long_window_ > 0 is guaranteed by the constructor.
    if (context.currentIndex() < long_window_ - 1) {
        return std::nullopt;
    }

    const bool invested =
        computeSma(short_window_, context) >
        computeSma(long_window_, context);

    if (context.hasTradingState()) {
        const double held = context.positionQuantity(instrument_index_);
        const double pending = context.pendingQuantity(instrument_index_);
        if (invested ? (held >= 0.0 && pending >= 0.0 && (held > 0.0 || pending > 0.0))
                     : (held == 0.0 && pending == 0.0)) {
            return std::nullopt;
        }
    } else {
        if (previous_signal_ && *previous_signal_ == invested) return std::nullopt;
        previous_signal_ = invested;
    }

    TargetWeights out;
    out.assign(context.numInstruments(), 0.0);
    out[instrument_index_] = invested ? 1.0 : 0.0;

    return PortfolioTarget{std::move(out)};
}
