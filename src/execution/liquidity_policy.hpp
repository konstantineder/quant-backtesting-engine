#pragma once

#include "market_data/historical_market_data.hpp"
#include "instrument/instrument_id.hpp"
#include <cmath>
#include <concepts>
#include <limits>
#include <stdexcept>

// Absolute units/contracts per instrument per execution bar. Positive infinity
// explicitly means unlimited. No policy may inspect future market data.
template<typename T>
concept LiquidityPolicy = requires(const T& policy, const HistoricalMarketData& data,
                                   InstrumentIndex index, std::size_t bar) {
    { policy.availableQuantity(data, index, bar) } -> std::same_as<double>;
};

struct UnlimitedLiquidity {
    double availableQuantity(const HistoricalMarketData&, InstrumentIndex, std::size_t) const {
        return std::numeric_limits<double>::infinity();
    }
};

// A deterministic proxy for opening liquidity, not participation in the current
// bar's realized volume. Uses only volume known before this bar's open.
class PreviousBarVolumeParticipation {
public:
    explicit PreviousBarVolumeParticipation(double rate) : rate_(rate) {
        if (!std::isfinite(rate) || rate < 0 || rate > 1) {
            throw std::invalid_argument("Participation rate must be in [0, 1]");
        }
    }
    double availableQuantity(const HistoricalMarketData& data,
                             InstrumentIndex index, std::size_t bar) const {
        (void)data.date(bar);
        if (bar == 0) return 0;
        return data.bar(bar - 1, index.value()).volume * rate_;
    }
    double rate() const noexcept { return rate_; }
private:
    double rate_;
};
