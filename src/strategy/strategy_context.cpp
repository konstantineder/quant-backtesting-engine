#include "strategy/strategy_context.hpp"

#include <stdexcept>
#include <algorithm>

StrategyContext::StrategyContext(const HistoricalMarketData& data, std::size_t current_index)
    : data_(data), current_index_(current_index) {
    if (current_index_ >= data_.numDates()) {
        throw std::out_of_range(
            "current_index out of range"
        );
    }
}

StrategyContext::StrategyContext(
    const HistoricalMarketData& data, std::size_t current_index,
    const Account& account, const AccountValuation& valuation,
    const PendingOrderBook& pending_orders
) : StrategyContext(data, current_index) {
    if (account.size() != data.numInstruments())
        throw std::invalid_argument("Account and market data differ in size");
    account_ = &account;
    valuation_ = &valuation;
    pending_orders_ = &pending_orders;
}

bool StrategyContext::hasTradingState() const noexcept { return account_ != nullptr; }

void StrategyContext::requireTradingState() const {
    if (!hasTradingState()) throw std::logic_error("Portfolio state is unavailable in a market-only StrategyContext");
}

std::size_t StrategyContext::historicalIndex(
    std::size_t lookback
) const {
    if (lookback > current_index_) {
        throw std::out_of_range(
            "lookback exceeds available history"
        );
    }

    return current_index_ - lookback;
}

Date StrategyContext::currentDate() const {
    return data_.date(currentIndex());
}

std::size_t StrategyContext::currentIndex() const noexcept {
    return current_index_;
}

std::size_t StrategyContext::numInstruments() const noexcept {
    return data_.numInstruments();
}

const std::vector<std::string>&
StrategyContext::instrumentIds() const noexcept {
    return data_.instrumentIds();
}

std::size_t StrategyContext::instrumentIndex(
    const std::string& instrument_id
) const {
    return data_.instrumentIndex(instrument_id);
}

Bar StrategyContext::bar(
    std::size_t instrument_index,
    std::size_t lookback
) const {
    if (lookback > current_index_) {
        throw std::out_of_range(
            "lookback exceeds available history"
        );
    }

    return data_.bar(current_index_ - lookback, instrument_index);
}

Bar StrategyContext::bar(
    const std::string& instrument_id,
    std::size_t lookback
) const {
    if (lookback > current_index_) {
        throw std::out_of_range(
            "lookback exceeds available history"
        );
    }

    return data_.bar(current_index_ - lookback, instrument_id);
}

double StrategyContext::close(
    std::size_t instrument_index,
    std::size_t lookback
) const {
    if (lookback > current_index_) {
        throw std::out_of_range(
            "lookback exceeds available history"
        );
    }

    return data_.close(current_index_ - lookback, instrument_index);
}

std::vector<double> StrategyContext::closePrices(
    std::size_t instrument_index,
    std::size_t window
) const {
    if (!window) throw std::invalid_argument("window must be positive");
    if (instrument_index >= numInstruments()) throw std::out_of_range("instrument_index out of range");
    if (window - 1 > current_index_) throw std::out_of_range("window exceeds available history");
    std::vector<double> closes;
    closes.reserve(window);
    for (std::size_t offset = window; offset > 0; --offset)
        closes.push_back(data_.close(current_index_ - (offset - 1), instrument_index));
    return closes;
}

double StrategyContext::positionQuantity(
    std::size_t instrument_index
) const {
    requireTradingState();
    return account_->position(InstrumentIndex{instrument_index}).quantity();
}

double StrategyContext::averageEntryPrice(
    std::size_t instrument_index
) const {
    requireTradingState();
    return account_->position(InstrumentIndex{instrument_index}).averagePrice();
}

double StrategyContext::pendingQuantity(
    std::size_t instrument_index
) const {
    requireTradingState();
    return pending_orders_->pendingQuantity(InstrumentIndex{instrument_index});
}

double StrategyContext::cash() const {
    requireTradingState();
    return valuation_->cash;
}

double StrategyContext::equity() const {
    requireTradingState();
    return valuation_->equity;
}

bool StrategyContext::inPosition() const {
    requireTradingState();
    return std::any_of(account_->positions().begin(), account_->positions().end(),
                       [](const PositionState& position) { return !position.isFlat(); });
}

bool StrategyContext::inPosition(
    std::size_t instrument_index
) const {
    return positionQuantity(instrument_index) != 0.0;
}
