#pragma once

#include "api.hpp"
#include "backtesting/batch/backtest_job.hpp"
#include "strategy/mean_reversion_strategy.hpp"
#include "strategy/sma_crossover_strategy.hpp"

namespace python_api {

// Pure native configuration: no Python references can enter a worker.
struct MeanReversionFactory {
    std::size_t instrument_index;
    std::size_t window;
    double entry;
    double exit;
    MeanReversionStrategy operator()() const {
        return MeanReversionStrategy{instrument_index, window, entry, exit};
    }
};

template<typename Strategy>
struct SmaFactory {
    std::size_t instrument_index;
    std::size_t short_window;
    std::size_t long_window;
    Strategy operator()() const { return Strategy{instrument_index, short_window, long_window}; }
};

using MeanReversionJob = NativeBacktestJob<MeanReversionFactory>;
using SmaCrossoverJob = NativeBacktestJob<SmaFactory<SmaCrossoverStrategy>>;
using StatefulSmaCrossoverJob = NativeBacktestJob<SmaFactory<StatefulSmaCrossoverStrategy>>;

void bindBatch(py::module_& module);

} // namespace python_api
