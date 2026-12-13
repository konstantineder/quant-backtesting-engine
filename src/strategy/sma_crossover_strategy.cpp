#include "strategy/sma_crossover_strategy.hpp"
#include <stdexcept>
#include <utility>

namespace {
void validateWindows(std::size_t short_window, std::size_t long_window) {
    if (!short_window || !long_window || short_window >= long_window)
        throw std::invalid_argument("Requires 0 < short_window < long_window");
}
StrategyDecision decision(const StrategyContext& context, std::size_t instrument,
                          bool invested, std::optional<bool>& previous) {
    if (context.hasTradingState()) {
        const double held = context.positionQuantity(instrument);
        const double pending = context.pendingQuantity(instrument);
        if (invested ? (held >= 0.0 && pending >= 0.0 && (held > 0.0 || pending > 0.0))
                     : (held == 0.0 && pending == 0.0)) return std::nullopt;
    } else {
        if (previous && *previous == invested) return std::nullopt;
        previous = invested;
    }
    TargetWeights target;
    target.assign(context.numInstruments(), 0.0);
    target[instrument] = invested ? 1.0 : 0.0;
    return PortfolioTarget{std::move(target)};
}
} // namespace

StatefulSmaCrossoverStrategy::StatefulSmaCrossoverStrategy(
    std::size_t instrument, std::size_t short_window, std::size_t long_window)
    : instrument_index_(instrument), short_sma_(short_window), long_sma_(long_window) {
    validateWindows(short_window, long_window);
}
StatefulSmaCrossoverStrategy StatefulSmaCrossoverStrategy::freshInstance() const {
    return StatefulSmaCrossoverStrategy{instrument_index_, shortWindow(), longWindow()};
}
StrategyDecision StatefulSmaCrossoverStrategy::onBar(const StrategyContext& context) {
    if (instrument_index_ >= context.numInstruments()) throw std::out_of_range("instrument_index out of range");
    const auto bar = context.currentIndex();
    if (last_bar_index_ ? bar != *last_bar_index_ + 1 : bar != 0)
        throw std::invalid_argument("Stateful SMA requires consecutive bars starting at zero; use freshInstance for a new run");
    const auto price = context.close(instrument_index_);
    const auto fast = short_sma_.update(price);
    const auto slow = long_sma_.update(price);
    last_bar_index_ = bar;
    if (!fast || !slow) return std::nullopt;
    return decision(context, instrument_index_, *fast > *slow, previous_signal_);
}
StatelessSmaCrossoverStrategy::StatelessSmaCrossoverStrategy(
    std::size_t instrument, std::size_t short_window, std::size_t long_window)
    : instrument_index_(instrument), short_window_(short_window), long_window_(long_window) {
    validateWindows(short_window, long_window);
}
StatelessSmaCrossoverStrategy StatelessSmaCrossoverStrategy::freshInstance() const {
    return StatelessSmaCrossoverStrategy{instrument_index_, short_window_, long_window_};
}
StrategyDecision StatelessSmaCrossoverStrategy::onBar(const StrategyContext& context) {
    if (instrument_index_ >= context.numInstruments()) throw std::out_of_range("instrument_index out of range");
    if (context.currentIndex() < long_window_ - 1) return std::nullopt;
    const auto fast = indicators::SMA::calculate(context.closePrices(instrument_index_, short_window_));
    const auto slow = indicators::SMA::calculate(context.closePrices(instrument_index_, long_window_));
    if (!fast || !slow) return std::nullopt;
    return decision(context, instrument_index_, *fast > *slow, previous_signal_);
}
