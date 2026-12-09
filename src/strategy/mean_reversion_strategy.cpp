#include "strategy/mean_reversion_strategy.hpp"
#include "strategy/strategy_policy.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

static_assert(StrategyPolicy<MeanReversionStrategy>);

MeanReversionStrategy::MeanReversionStrategy(
    std::size_t instrument_index, std::size_t window, double entry, double exit
) : instrument_index_(instrument_index), window_(window), entry_(entry), exit_(exit) {
    if (window_ < 2 || !std::isfinite(entry_) || !std::isfinite(exit_) ||
        exit_ < 0 || entry_ <= exit_) {
        throw std::invalid_argument("Mean reversion requires window >= 2 and finite entry > exit >= 0");
    }
}

MeanReversionStrategy MeanReversionStrategy::freshInstance() const {
    return MeanReversionStrategy{instrument_index_, window_, entry_, exit_};
}

std::size_t MeanReversionStrategy::instrumentIndex() const noexcept { return instrument_index_; }
std::size_t MeanReversionStrategy::window() const noexcept { return window_; }
double MeanReversionStrategy::entry() const noexcept { return entry_; }
double MeanReversionStrategy::exit() const noexcept { return exit_; }

std::optional<double> MeanReversionStrategy::computeZScore(const StrategyContext& context) const {
    // Independent batch computation, deliberately separate from graph kernels.
    // Center at an observed price before summing to preserve small variations
    // around large price levels. A second pass gives the population variance.
    const long double origin = context.close(instrument_index_, window_ - 1);
    long double mean_offset = 0;
    for (std::size_t lookback = 0; lookback < window_; ++lookback)
        mean_offset += static_cast<long double>(context.close(instrument_index_, lookback)) - origin;
    mean_offset /= window_;
    long double squared = 0;
    for (std::size_t lookback = 0; lookback < window_; ++lookback) {
        const long double delta = (static_cast<long double>(context.close(instrument_index_, lookback)) - origin) - mean_offset;
        squared += delta * delta;
    }
    const double mean = static_cast<double>(origin + mean_offset);
    const double deviation = static_cast<double>(std::sqrt(squared / window_));
    if (!std::isfinite(mean) || !std::isfinite(deviation))
        throw std::overflow_error("Non-finite mean-reversion statistic");
    if (deviation == 0) return std::nullopt;
    const double z = (context.close(instrument_index_) - mean) / deviation;
    if (!std::isfinite(z)) throw std::overflow_error("Non-finite mean-reversion z-score");
    return z;
}

StrategyDecision MeanReversionStrategy::onBar(const StrategyContext& context) {
    if (instrument_index_ >= context.numInstruments())
        throw std::out_of_range("instrument_index out of range for market data");
    if (context.currentIndex() < window_ - 1) return std::nullopt;
    const auto z = computeZScore(context);
    if (!z) return std::nullopt;

    double target;
    if (*z < -entry_) target = 1.0;
    else if (*z > entry_) target = -1.0;
    else if (*z >= -exit_ && *z <= exit_) target = 0.0;
    else return std::nullopt;

    if (previous_target_ && *previous_target_ == target) return std::nullopt;
    TargetWeights weights;
    weights.assign(context.numInstruments(), 0.0);
    weights[instrument_index_] = target;
    previous_target_ = target;
    return PortfolioTarget{std::move(weights)};
}
