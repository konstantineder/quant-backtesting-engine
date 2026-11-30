#pragma once

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <variant>

template<SlippagePolicy S, CommissionPolicy C, LiquidityPolicy L>
Fill ExecutionModel<S, C, L>::quote(
    const OrderState& state, double quantity, const HistoricalMarketData& data,
    const InstrumentUniverse& universe, std::size_t bar
) const {
    const Date date = data.date(bar);
    if (state.isTerminal() || state.submittedBarIndex() >= bar) {
        throw std::invalid_argument("Cannot quote a terminal or ineligible order");
    }
    if (!std::holds_alternative<MarketOrder>(state.order())) {
        throw std::invalid_argument("ExecutionModel supports market orders only");
    }
    if (!std::isfinite(quantity) || quantity == 0 ||
        std::signbit(quantity) != std::signbit(state.remainingQuantity()) ||
        std::abs(quantity) > std::abs(state.remainingQuantity())) {
        throw std::invalid_argument("Quote quantity must fit the remaining order");
    }
    const double reference = data.bar(bar, state.instrument().value()).open;
    if (!std::isfinite(reference) || reference <= 0) {
        throw std::invalid_argument("Execution requires a finite positive open price");
    }
    const double price = slippage_.executionPrice(reference, quantity);
    const double multiplier = InstrumentTradingSpec::forInstrument(
        universe.instrument(state.instrument())).contractMultiplier();
    const double fee = commission_.calculate(price, quantity, multiplier);
    return Fill::fromOrder(state.order(), quantity, price, fee, date, bar);
}

template<SlippagePolicy S, CommissionPolicy C, LiquidityPolicy L>
std::vector<Fill> ExecutionModel<S, C, L>::execute(
    const PendingOrderBook& book, const HistoricalMarketData& data,
    const InstrumentUniverse& universe, std::size_t bar
) const {
    (void)data.date(bar); // Reject invalid bars even when the book is empty.
    std::vector<Fill> fills;
    fills.reserve(book.size());
    std::vector<double> budgets(universe.size(), 0.0);
    std::vector<bool> initialized(universe.size(), false);
    for (const OrderState& state : book.orders()) {
        if (state.isTerminal() || state.submittedBarIndex() >= bar) continue;
        const auto slot = state.instrument().value();
        if (slot >= universe.size()) throw std::out_of_range("Order outside universe");
        if (!initialized[slot]) {
            budgets[slot] = liquidity_.availableQuantity(data, state.instrument(), bar);
            if (std::isnan(budgets[slot]) || budgets[slot] < 0) {
                throw std::invalid_argument("Liquidity budget must be nonnegative");
            }
            initialized[slot] = true;
        }
        const double amount = std::min(std::abs(state.remainingQuantity()), budgets[slot]);
        if (amount == 0) continue; // No zero fills and no fees on unexecuted orders.
        fills.push_back(quote(state, std::copysign(amount, state.remainingQuantity()),
                              data, universe, bar));
        budgets[slot] -= amount;
    }
    // Budgets are conservatively allocated to candidates. If admission rejects
    // one, its allocation is not reassigned within this bar.
    return fills;
}
