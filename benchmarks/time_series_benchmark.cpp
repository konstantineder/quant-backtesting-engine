#include "backtesting/backtest_engine.hpp"
#include "strategy/dsl/graph_builder.hpp"
#include "strategy/dsl/time_series.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/graph_evaluator.hpp"
#include "strategy/graph_strategy.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <new>
#include <sstream>
#include <string>
#include <sys/resource.h>
#include <type_traits>

namespace {
// This executable is serial. Count C++ new/new[] (including aligned forms),
// not C malloc/Eigen allocations; reported explicitly in the results.
bool tracking = false;
std::size_t allocation_count = 0, allocation_bytes = 0;
volatile double checksum = 0;
void count(std::size_t size) {
    if (tracking) { ++allocation_count; allocation_bytes += size; }
}
}
void* operator new(std::size_t size) {
    if (auto* p = std::malloc(size ? size : 1)) { count(size); return p; }
    throw std::bad_alloc{};
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void* operator new(std::size_t size, std::align_val_t alignment) {
    void* p = nullptr;
    if (posix_memalign(&p, static_cast<std::size_t>(alignment), size ? size : 1) != 0) throw std::bad_alloc{};
    count(size);
    return p;
}
void* operator new[](std::size_t size, std::align_val_t alignment) { return ::operator new(size, alignment); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }

namespace {
using Clock = std::chrono::steady_clock;
struct Series { std::vector<Date> dates; std::vector<Bar> bars; };
Date date(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-') throw std::invalid_argument("Invalid CSV date");
    const std::chrono::year_month_day parsed{std::chrono::year{std::stoi(value.substr(0, 4))},
        std::chrono::month{static_cast<unsigned>(std::stoul(value.substr(5, 2)))},
        std::chrono::day{static_cast<unsigned>(std::stoul(value.substr(8, 2)))}};
    if (!parsed.ok()) throw std::invalid_argument("Invalid CSV calendar date");
    return std::chrono::sys_days{parsed};
}
Series read(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Missing frozen Yahoo data: " + path.string());
    std::string line;
    std::getline(input, line);
    if (line != "Date,Open,High,Low,Close,Volume") throw std::invalid_argument("Unexpected OHLCV CSV header");
    Series result;
    while (std::getline(input, line)) {
        std::stringstream row(line);
        std::vector<std::string> fields;
        std::string field;
        while (std::getline(row, field, ',')) fields.push_back(field);
        if (fields.size() != 6) throw std::invalid_argument("Malformed OHLCV row");
        result.dates.push_back(date(fields[0]));
        std::array<double, 5> values;
        for (std::size_t i = 0; i < 5; ++i) {
            std::size_t consumed = 0;
            values[i] = std::stod(fields[i + 1], &consumed);
            if (consumed != fields[i + 1].size() || !std::isfinite(values[i])) throw std::invalid_argument("Invalid CSV number");
        }
        result.bars.push_back({values[0], values[1], values[2], values[3], values[4]});
    }
    if (result.dates.size() < 2400 || result.dates.back() - result.dates.front() < std::chrono::days{10 * 365 - 7})
        throw std::invalid_argument("Benchmark requires ten calendar years of daily observations");
    return result;
}
HistoricalMarketData data(const std::vector<Series>& sources, const std::vector<std::string>& ids) {
    const auto rows = sources.front().dates.size();
    OHLCVData values;
    values.open = MarketMatrix(rows, sources.size());
    values.high = values.open; values.low = values.open; values.close = values.open; values.volume = values.open;
    for (std::size_t slot = 0; slot < sources.size(); ++slot) {
        if (sources[slot].dates != sources.front().dates) throw std::invalid_argument("Yahoo trading calendars differ; no implicit filling");
        for (std::size_t bar = 0; bar < rows; ++bar) {
            const auto& value = sources[slot].bars[bar];
            values.open(bar, slot) = value.open; values.high(bar, slot) = value.high;
            values.low(bar, slot) = value.low; values.close(bar, slot) = value.close; values.volume(bar, slot) = value.volume;
        }
    }
    return HistoricalMarketData{sources.front().dates, ids, std::move(values)};
}

// One untimed warm-up, then seven independent timed samples. Preparation is
// excluded. Normalize by updates, graph bars, backtest bars, or initializations.
template<typename Prepare, typename Run>
void measure(std::ostream& output, const std::string& name, std::size_t window,
             std::size_t instruments, std::size_t operations, Prepare prepare, Run run) {
    { auto state = prepare(); checksum = run(state); }
    std::vector<double> times, counts, bytes;
    times.reserve(7); counts.reserve(7); bytes.reserve(7);
    for (int sample = 0; sample < 7; ++sample) {
        auto state = prepare();
        allocation_count = allocation_bytes = 0;
        const auto start = Clock::now();
        tracking = true;
        double sum;
        try { sum = run(state); }
        catch (...) { tracking = false; throw; }
        tracking = false;
        const auto end = Clock::now();
        checksum = sum;
        times.push_back(std::chrono::duration<double, std::nano>(end - start).count() / operations);
        counts.push_back(double(allocation_count) / operations);
        bytes.push_back(double(allocation_bytes) / operations);
    }
    std::sort(times.begin(), times.end()); std::sort(counts.begin(), counts.end()); std::sort(bytes.begin(), bytes.end());
    output << name << ',' << window << ',' << instruments << ',' << operations << ','
           << times[3] << ',' << times.front() << ',' << times.back() << ','
           << 1e9 / times[3] << ',' << counts[3] << ',' << bytes[3] << '\n';
    output.flush();
    std::cerr << name << " window=" << window << " instruments=" << instruments << ": " << times[3] << " ns/op\n";
}

template<typename State>
void kernel(std::ostream& output, const std::string& name, std::size_t periods,
            std::size_t window, const std::vector<double>& prices, std::size_t batch) {
    measure(output, name, window, 1, prices.size() * batch, [&] {
        std::vector<State> states;
        states.reserve(batch);
        for (std::size_t i = 0; i < batch; ++i) {
            states.emplace_back(periods);
            for (std::size_t j = 0; j < window; ++j) (void)states.back().update(prices[j % prices.size()]);
        }
        return states;
    }, [&](auto& states) {
        double sum = 0;
        for (auto& state : states) {
            for (const auto price : prices) {
                const auto result = state.update(price);
                sum += result.value_or(0);
            }
        }
        return sum;
    });
}

// Measure the public stateless API rather than mutating private rebuild counters.
template<typename Indicator>
void calculation(std::ostream& output, const std::string& name, std::size_t window,
                 const std::vector<double>& prices, std::size_t batch) {
    measure(output, name, window, 1, prices.size() * batch,
        [&] { return std::vector<Observation>(window, prices.front()); },
        [&](auto& samples) {
            double sum = 0;
            for (std::size_t repetition = 0; repetition < batch; ++repetition) {
                for (std::size_t i = 0; i < prices.size(); ++i) {
                    samples[i % window] = prices[i];
                    sum += Indicator::calculate(samples).value_or(0);
                }
            }
            return sum;
        });
}

std::shared_ptr<const CompiledStrategyGraph> graph(
    const InstrumentUniverse& universe, std::size_t window, bool nested
) {
    using namespace strategy::dsl;
    GraphBuilder builder;
    std::vector<std::pair<InstrumentId, Expression>> targets;
    for (const auto& id : universe.ids()) {
        const auto price = builder.close(id);
        const auto mean = sma(price, window);
        const auto volatility = rollingStd(price, window);
        const auto previous = lag(price, 2);
        auto target = where(volatility > 0.0, mean, previous);
        if (nested) target = sma(returns(target), window);
        targets.emplace_back(id, target);
    }
    builder.setOutput(std::move(targets));
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(builder.graph(), universe));
}

void graphBench(std::ostream& output, const std::shared_ptr<const CompiledStrategyGraph>& plan,
                const HistoricalMarketData& market, std::size_t batch, std::size_t window, bool nested) {
    measure(output, nested ? "graph_nested" : "graph", window, market.numInstruments(), market.numDates() * batch, [&] {
        std::vector<GraphRuntimeState> runtimes;
        runtimes.reserve(batch);
        for (std::size_t i = 0; i < batch; ++i) runtimes.emplace_back(plan);
        return runtimes;
    }, [&](auto& runtimes) {
        double sum = 0;
        const GraphEvaluator evaluator;
        for (auto& runtime : runtimes) {
            for (std::size_t bar = 0; bar < market.numDates(); ++bar) {
                const auto values = evaluator.evaluate(StrategyContext{market, bar}, runtime);
                const auto target = plan->output().targets_by_instrument[0];
                if (runtime.isValid(target)) sum += std::get<double>(values[target.value()]);
            }
        }
        return sum;
    });
}

// The graph benchmark still measures GraphStrategy, constructed with the
// low-level symbolic node API. It is not the standalone native strategy.
StrategyGraph meanReversionGraph(InstrumentId instrument) {
    StrategyGraph graph;
    const auto price = graph.add(MarketDataNode{instrument, MarketDataField::CLOSE});
    const auto mean = graph.sma(price, 20);
    const auto deviation = graph.rollingStd(price, 20);
    const auto zero = graph.add(ConstantNode{0.0});
    const auto one = graph.add(ConstantNode{1.0});
    const auto minus_one = graph.add(ConstantNode{-1.0});
    const auto usable = graph.add(CompareNode{ComparisonOperator::GREATER, deviation, zero});
    const auto denominator = graph.add(WhereNode{usable, deviation, one});
    const auto difference = graph.add(SubtractNode{price, mean});
    const auto z = graph.add(DivideNode{difference, denominator});
    const auto lower_entry = graph.add(ConstantNode{-2.0});
    const auto upper_entry = graph.add(ConstantNode{2.0});
    const auto buy = graph.add(CompareNode{ComparisonOperator::LESS, z, lower_entry});
    const auto sell = graph.add(CompareNode{ComparisonOperator::GREATER, z, upper_entry});
    const auto lower_exit = graph.add(ConstantNode{-0.5});
    const auto upper_exit = graph.add(ConstantNode{0.5});
    const auto above_exit = graph.add(CompareNode{ComparisonOperator::GREATER_EQUAL, z, lower_exit});
    const auto below_exit = graph.add(CompareNode{ComparisonOperator::LESS_EQUAL, z, upper_exit});
    const auto flatten = graph.add(AndNode{above_exit, below_exit});
    const auto entry = graph.add(OrNode{buy, sell});
    const auto trigger = graph.add(OrNode{entry, flatten});
    const auto emit = graph.add(AndNode{usable, trigger});
    const auto short_or_flat = graph.add(WhereNode{sell, minus_one, zero});
    const auto target = graph.add(WhereNode{buy, one, short_or_flat});
    graph.setOutputDefinition({TargetKind::WEIGHTS, {{instrument, target}}, emit});
    return graph;
}

int mainImpl(int argc, char** argv) {
    if (argc < 3 || argc > 4) throw std::invalid_argument("Usage: time_series_benchmark DATA_DIR RESULT_DIR [BATCH=100]");
    const std::filesystem::path input{argv[1]}, destination{argv[2]};
    const auto batch = argc == 4 ? std::stoul(argv[3]) : 100;
    if (batch == 0) throw std::invalid_argument("Batch must be positive");
    std::filesystem::create_directories(destination);
    const std::vector<std::string> ids{"MSFT", "AAPL", "SPY"};
    std::vector<Series> sources;
    for (const auto& id : ids) sources.push_back(read(input / (id + ".csv")));
    const auto single = data({sources[0]}, {ids[0]});
    const auto multiple = data(sources, ids);
    std::vector<double> prices;
    for (const auto& bar : sources[0].bars) prices.push_back(bar.close);
    // Keep timed streams reasonably short; periodic rebuilds remain included.
    if (prices.size() >= 4096) throw std::invalid_argument("Ordinary-update benchmark requires fewer than 4096 observations per prepared state");
    InstrumentRegistry registry;
    for (const auto& id : ids) registry.registerInstrument(Equity{id, id});
    const auto one = InstrumentUniverse::fromInstrumentIds(std::vector<std::string>{ids[0]}, registry);
    const auto all = InstrumentUniverse::fromInstrumentIds(ids, registry);
    std::ofstream output(destination / "measurements.csv");
    if (!output) throw std::runtime_error("Cannot create benchmark output");
    output << std::setprecision(12)
           << "workload,window,instruments,operations,median_ns_per_op,min_ns_per_op,max_ns_per_op,ops_per_second,cpp_new_calls_per_op,cpp_new_bytes_per_op\n";
    for (const std::size_t window : {5, 20, 100, 252}) {
        kernel<indicators::Lag>(output, "lag_ordinary", window, window, prices, batch);
        kernel<indicators::SMA>(output, "sma_ordinary", window, window, prices, batch);
        kernel<indicators::RollingStd>(output, "rolling_std_ordinary", window, window, prices, batch);
        calculation<indicators::SMA>(output, "sma_calculate", window, prices, std::max<std::size_t>(1, batch / 10));
        calculation<indicators::RollingStd>(output, "rolling_std_calculate", window, prices, std::max<std::size_t>(1, batch / 10));
        graphBench(output, graph(one, window, false), single, batch, window, false);
        graphBench(output, graph(one, window, true), single, batch, window, true);
    }
    graphBench(output, graph(all, 20, true), multiple, batch, 20, true);
    const auto plan = graph(all, 20, true);
    measure(output, "runtime_init_destroy", 20, 3, batch, [] { return 0; }, [&](auto&) {
        double sum = 0;
        for (std::size_t i = 0; i < batch; ++i) { GraphRuntimeState runtime{plan}; sum += runtime.values().size(); }
        return sum;
    });
    auto reference = meanReversionGraph(InstrumentId{"MSFT"});
    measure(output, "compile", 20, 1, batch, [] { return 0; }, [&](auto&) {
        double sum = 0;
        for (std::size_t i = 0; i < batch; ++i) sum += GraphCompiler::compile(reference, one).nodes().size();
        return sum;
    });
    const auto strategy_plan = std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(reference, one));
    const BacktestEngine engine{BacktestConfig{}};
    measure(output, "backtest", 20, 1, single.numDates() * batch, [] { return 0; }, [&](auto&) {
        double sum = 0;
        for (std::size_t i = 0; i < batch; ++i) {
            GraphStrategy strategy{strategy_plan};
            sum += engine.run(strategy, one, single).finalValuation().equity;
        }
        return sum;
    });
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
    const auto peak_bytes = usage.ru_maxrss;
#else
    const auto peak_bytes = usage.ru_maxrss * 1024;
#endif
    std::size_t history_slots = 0;
    for (const auto& node : plan->nodes()) {
        std::visit([&](const auto& compiled) {
            if constexpr (requires { compiled.periods; }) history_slots += compiled.periods;
            else if constexpr (requires { compiled.window; }) history_slots += compiled.window;
        }, node);
    }
    const auto buffers = history_slots * sizeof(Observation);
    std::ofstream metadata(destination / "native_environment.json");
    metadata << "{\n  \"compiler\": \"" << __VERSION__ << "\",\n  \"build_type\": \"" << QBE_BENCHMARK_BUILD_TYPE
             << "\",\n  \"batch\": " << batch << ",\n  \"samples\": 7,\n  \"warmup_samples\": 1,\n"
             << "  \"bars_per_series\": " << single.numDates() << ",\n  \"sizeof_compiled_node\": " << sizeof(CompiledNode)
             << ",\n  \"sizeof_observation\": " << sizeof(Observation)
             << ",\n  \"example_plan_nodes\": " << plan->nodes().size()
             << ",\n  \"example_plan_node_storage_bytes\": " << plan->nodes().size() * sizeof(CompiledNode)
             << ",\n  \"example_runtime_history_payload_bytes\": " << buffers
             << ",\n  \"example_runtime_state_count\": " << plan->stateCount()
             << ",\n  \"sizeof_time_series_state\": " << sizeof(TimeSeriesState)
             << ",\n  \"example_runtime_state_storage_bytes\": " << plan->stateCount() * sizeof(TimeSeriesState)
             << ",\n  \"process_peak_rss_bytes\": " << peak_bytes << "\n}\n";
    if (!output || !metadata) throw std::runtime_error("Failed to write benchmark output");
    return 0;
}
} // namespace
int main(int argc, char** argv) {
    try { return mainImpl(argc, argv); }
    catch (const std::exception& error) { tracking = false; std::cerr << error.what() << '\n'; return 1; }
}
