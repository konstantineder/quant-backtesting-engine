#pragma once

#include "market_data/historical_market_data.hpp"
#include "account/account.hpp"
#include "analytics/account_valuation.hpp"
#include "order/pending_order_book.hpp"

#include <cstddef>
#include <string>
#include <vector>

class StrategyContext {
public:
    // Market-only context for indicator evaluation and signal diagnostics.
    // Portfolio queries require the full constructor and otherwise throw.
    StrategyContext(const HistoricalMarketData& data, std::size_t current_index);

    StrategyContext(
        const HistoricalMarketData& data,
        std::size_t current_index,
        const Account& account,
        const AccountValuation& valuation,
        const PendingOrderBook& pending_orders
    );

    Date currentDate() const;

    std::size_t currentIndex() const noexcept;
    std::size_t numInstruments() const noexcept;

    const std::vector<std::string>&
    instrumentIds() const noexcept;

    std::size_t instrumentIndex(
        const std::string& instrument_id
    ) const;

    Bar bar(
        std::size_t instrument_index,
        std::size_t lookback = 0
    ) const;

    Bar bar(
        const std::string& instrument_id,
        std::size_t lookback = 0
    ) const;

    double close(
        std::size_t instrument_index,
        std::size_t lookback = 0
    ) const;

    // Oldest to newest, including the current bar; owns its storage.
    std::vector<double> closePrices(
        std::size_t instrument_index,
        std::size_t window
    ) const;

    bool inPosition(
        std::size_t instrument_index
    ) const;

    bool inPosition() const;

    [[nodiscard]]
    double positionQuantity(
        std::size_t instrument_index
    ) const;

    [[nodiscard]]
    double averageEntryPrice(
        std::size_t instrument_index
    ) const;

    [[nodiscard]]
    double pendingQuantity(
        std::size_t instrument_index
    ) const;

    [[nodiscard]]
    double cash() const;

    [[nodiscard]]
    double equity() const;

    [[nodiscard]] bool hasTradingState() const noexcept;

private:
    std::size_t historicalIndex(
        std::size_t lookback
    ) const;

    const HistoricalMarketData& data_;
    std::size_t current_index_;
    void requireTradingState() const;

    const Account* account_ = nullptr;
    const AccountValuation* valuation_ = nullptr;
    const PendingOrderBook* pending_orders_ = nullptr;
};
