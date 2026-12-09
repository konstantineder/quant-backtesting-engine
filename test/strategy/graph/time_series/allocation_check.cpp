#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
std::atomic<std::size_t> allocations{0};
}

// A separate executable keeps allocation instrumentation out of GoogleTest.
void* operator new(std::size_t size) {
    if (void* storage = std::malloc(size == 0 ? 1 : size)) {
        allocations.fetch_add(1, std::memory_order_relaxed);
        return storage;
    }
    throw std::bad_alloc{};
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* storage) noexcept { std::free(storage); }
void operator delete[](void* storage) noexcept { std::free(storage); }

int main() {
    constexpr std::size_t bars_count = 10000;
    InstrumentRegistry registry;
    registry.registerInstrument(Equity{"AAPL", "AAPL"});
    const InstrumentUniverse universe{{InstrumentId{"AAPL"}}, registry};
    StrategyGraph graph;
    const auto price = graph.add(MarketDataNode{InstrumentId{"AAPL"}, MarketDataField::CLOSE});
    const auto lag = graph.lag(price, 2);
    const auto sma = graph.sma(lag, 16);
    const auto stddev = graph.rollingStd(sma, 16);
    graph.setOutputDefinition({TargetKind::WEIGHTS,
        {{InstrumentId{"AAPL"}, stddev}}, std::nullopt});
    const auto plan = std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
    GraphRuntimeState runtime{plan};
    const GraphEvaluator evaluator{};

    OHLCVData bars;
    bars.close = MarketMatrix::Constant(bars_count, 1, 100.0);
    bars.open = bars.close;
    bars.high = bars.close;
    bars.low = bars.close;
    bars.volume = bars.close;
    std::vector<Date> dates;
    dates.reserve(bars_count);
    const Date start = std::chrono::sys_days{std::chrono::year{2024} / 1 / 1};
    for (std::size_t i = 0; i < bars_count; ++i) dates.push_back(start + std::chrono::days{i});
    const HistoricalMarketData data{dates, {"AAPL"}, bars};

    const auto before = allocations.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < bars_count; ++i) {
        (void)evaluator.evaluate(StrategyContext{data, i}, runtime);
    }
    const auto count = allocations.load(std::memory_order_relaxed) - before;
    if (count != 0 || !runtime.isValid(stddev) || std::get<double>(runtime.values()[stddev.value()]) != 0.0) {
        std::cerr << "Evaluation allocated " << count << " times or returned an incorrect result\n";
        return 1;
    }
}
