#pragma once

#include "backtesting/backtest_engine.hpp"
#include "backtesting/batch/backtest_job.hpp"
#include "strategy/graph/graph_compiler.hpp"
#include "strategy/graph/strategy_graph.hpp"

#include <gtest/gtest.h>
#include <chrono>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace batch_test {

inline HistoricalMarketData data(const std::vector<std::string>& ids = {"MSFT"}) {
    const std::vector<double> closes{100., 102., 104., 101., 99., 103.};
    const auto rows = static_cast<Eigen::Index>(closes.size());
    const auto columns = static_cast<Eigen::Index>(ids.size());
    OHLCVData bars;
    bars.open = bars.high = bars.low = bars.close = MarketMatrix::Zero(rows, columns);
    bars.volume = MarketMatrix::Constant(rows, columns, 100000.);
    std::vector<Date> dates;
    for (Eigen::Index bar = 0; bar < rows; ++bar) {
        dates.push_back(std::chrono::sys_days{std::chrono::year{2024}/1/1} + std::chrono::days{bar});
        for (Eigen::Index slot = 0; slot < columns; ++slot) {
            const double price = closes[bar] + 10. * slot;
            bars.open(bar, slot) = bars.high(bar, slot) = bars.low(bar, slot) = bars.close(bar, slot) = price;
        }
    }
    return HistoricalMarketData{std::move(dates), ids, std::move(bars)};
}

inline InstrumentRegistry registry() {
    InstrumentRegistry result;
    result.registerInstrument(Equity{"MSFT", "MSFT"});
    result.registerInstrument(Equity{"AAPL", "AAPL"});
    return result;
}

inline std::shared_ptr<const CompiledStrategyGraph> plan(const InstrumentUniverse& universe) {
    StrategyGraph graph;
    const auto parameter = graph.add(ParameterNode{graph.addParameter({"weight", .5})});
    const auto target = graph.add(SMANode{parameter, 2});
    const auto zero = graph.add(ConstantNode{0.});
    std::vector<TargetOutput> targets;
    for (std::size_t slot = 0; slot < universe.size(); ++slot) {
        targets.push_back({universe.id(InstrumentIndex{slot}), slot == 0 ? target : zero});
    }
    graph.setOutputDefinition({TargetKind::WEIGHTS, std::move(targets), std::nullopt, EmissionMode::ON_CHANGE});
    return std::make_shared<const CompiledStrategyGraph>(GraphCompiler::compile(graph, universe));
}

inline void expectSameResult(const BacktestResult& first, const BacktestResult& second) {
    ASSERT_EQ(first.numBars(), second.numBars());
    EXPECT_EQ(std::vector(first.dates().begin(), first.dates().end()),
              std::vector(second.dates().begin(), second.dates().end()));
    EXPECT_EQ(std::vector(first.equityCurve().begin(), first.equityCurve().end()),
              std::vector(second.equityCurve().begin(), second.equityCurve().end()));
    ASSERT_EQ(first.fills().size(), second.fills().size());
    for (std::size_t i = 0; i < first.fills().size(); ++i) {
        const auto& a = first.fills()[i];
        const auto& b = second.fills()[i];
        EXPECT_EQ(a.orderId(), b.orderId());
        EXPECT_EQ(a.instrument(), b.instrument());
        EXPECT_EQ(a.date(), b.date());
        EXPECT_EQ(a.barIndex(), b.barIndex());
        EXPECT_DOUBLE_EQ(a.quantity(), b.quantity());
        EXPECT_DOUBLE_EQ(a.price(), b.price());
        EXPECT_DOUBLE_EQ(a.fee(), b.fee());
    }
    ASSERT_EQ(first.signals().size(), second.signals().size());
    for (std::size_t i = 0; i < first.signals().size(); ++i) {
        const auto& a = first.signals()[i];
        const auto& b = second.signals()[i];
        EXPECT_EQ(a.bar_index, b.bar_index);
        EXPECT_EQ(a.date, b.date);
        ASSERT_EQ(a.target.index(), b.target.index());
        std::visit([&](const auto& target) {
            const auto& other = std::get<std::decay_t<decltype(target)>>(b.target);
            ASSERT_EQ(target.size(), other.size());
            for (std::size_t slot = 0; slot < target.size(); ++slot) EXPECT_DOUBLE_EQ(target[slot], other[slot]);
        }, a.target);
    }
    EXPECT_EQ(first.rejections().size(), second.rejections().size());
    EXPECT_DOUBLE_EQ(first.finalValuation().cash, second.finalValuation().cash);
    EXPECT_DOUBLE_EQ(first.finalValuation().equity, second.finalValuation().equity);
    EXPECT_DOUBLE_EQ(first.finalValuation().total_fees, second.finalValuation().total_fees);
    EXPECT_DOUBLE_EQ(first.metrics().total_return, second.metrics().total_return);
    EXPECT_DOUBLE_EQ(first.metrics().max_drawdown, second.metrics().max_drawdown);
    EXPECT_DOUBLE_EQ(first.metrics().volatility, second.metrics().volatility);
    EXPECT_DOUBLE_EQ(first.metrics().sharpe_ratio, second.metrics().sharpe_ratio);
    EXPECT_EQ(first.metrics().annual_return, second.metrics().annual_return);
}

} // namespace batch_test
