#pragma once

#include "market_data/historical_market_data.hpp"
#include "instrument/instrument_universe.hpp"

#include <functional>

// Borrowed, read-only inputs. Data, universe and its registry must outlive the
// complete batch; do not mutate or move them while a batch is executing.
// A runner must join all workers before returning. Copying this view extends
// none of these lifetimes. reference_wrapper rejects direct rvalue resources.
class BatchContext {
public:
    BatchContext(
        std::reference_wrapper<const HistoricalMarketData> market_data,
        std::reference_wrapper<const InstrumentUniverse> universe
    ): market_data_(market_data), universe_(universe) {
        universe_.get().validateAlignment(
            market_data_.get().instrumentIds()
        );
    }

    const HistoricalMarketData& marketData() const noexcept {
        return market_data_.get();
    }
    const InstrumentUniverse& universe() const noexcept {
        return universe_.get();
    }

private:
    std::reference_wrapper<const HistoricalMarketData> market_data_;
    std::reference_wrapper<const InstrumentUniverse> universe_;
};
