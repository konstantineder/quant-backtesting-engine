#pragma once
#include "account/account.hpp"
#include "financing/financing_config.hpp"
#include "market_data/historical_market_data.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

class FinancingModel {
public:
    explicit FinancingModel(FinancingConfig config) : config_(std::move(config)) {
        for (double rate : {config_.cash_interest_rate, config_.borrowing_rate,
                            config_.short_borrow_rate}) {
            if (!std::isfinite(rate) || rate < 0) {
                throw std::invalid_argument("Financing rates must be finite and nonnegative");
            }
        }
        if (!std::isfinite(config_.day_count_basis) || config_.day_count_basis <= 0) {
            throw std::invalid_argument("Day count basis must be finite and positive");
        }
        for (const auto& payment : config_.dividends) {
            if (!std::isfinite(payment.amount_per_unit) || payment.amount_per_unit < 0) {
                throw std::invalid_argument("Dividend per unit must be finite and nonnegative");
            }
        }
    }

    // Called once before any run state changes. Never silently drop a payment.
    void validateSchedule(const InstrumentUniverse& universe,
                          const HistoricalMarketData& data) const {
        for (const auto& payment : config_.dividends) {
            if (payment.instrument.value() >= universe.size()) {
                throw std::out_of_range("Dividend instrument outside universe");
            }
            // In this MVP dividends are for equities, not option contracts.
            if (!std::holds_alternative<Equity>(universe.instrument(payment.instrument))) {
                throw std::invalid_argument("Dividend schedule supports equities only");
            }
            bool found = false;
            for (std::size_t bar = 0; bar < data.numDates(); ++bar) {
                if (data.date(bar) == payment.date) { found = true; break; }
            }
            if (!found) throw std::invalid_argument("Dividend date must match a market bar");
        }
    }

    // Snapshot of the carried account: interest accrues over actual calendar
    // days since the previous bar; shorts use the previous CLOSE, never this
    // bar's open/close. Events below are all computed from the same snapshot.
    std::vector<AccountEvent> events(const Account& account,
                                     const HistoricalMarketData& data,
                                     const InstrumentUniverse& universe,
                                     std::size_t bar) const {
        const Date date = data.date(bar);
        std::vector<AccountEvent> result;
        const auto append = [&](AccountEventType type, double amount,
                                std::optional<InstrumentIndex> index = std::nullopt) {
            if (!std::isfinite(amount)) throw std::overflow_error("Account event overflow");
            if (amount != 0) result.emplace_back(type, amount, date, bar, index);
        };
        // Evaluate zero rates before notionals, avoiding spurious overflow for
        // disabled features. Long-double intermediates avoid premature overflow.
        if (bar > 0) {
            const long double days = (date - data.date(bar - 1)).count();
            const long double fraction = days / config_.day_count_basis;
            if (account.cash() > 0 && config_.cash_interest_rate > 0) {
                append(AccountEventType::CASH_INTEREST,
                       checked(account.cash() * fraction * config_.cash_interest_rate));
            } else if (account.cash() < 0 && config_.borrowing_rate > 0) {
                append(AccountEventType::BORROWING_COST,
                       checked(account.cash() * fraction * config_.borrowing_rate));
            }
            if (config_.short_borrow_rate > 0) {
                for (std::size_t slot = 0; slot < account.size(); ++slot) {
                    const InstrumentIndex index{slot};
                    const double quantity = account.position(index).quantity();
                    if (quantity >= 0 || !std::holds_alternative<Equity>(
                            universe.instrument(index))) continue;
                    append(AccountEventType::SHORT_BORROW_FEE,
                           checked(static_cast<long double>(quantity) *
                               account.spec(index).contractMultiplier() *
                               data.close(bar - 1, slot) * fraction * config_.short_borrow_rate),
                           index);
                }
            }
        }
        for (const auto& payment : config_.dividends) {
            if (payment.date == date && payment.amount_per_unit != 0) {
                append(AccountEventType::DIVIDEND,
                       checked(static_cast<long double>(account.position(payment.instrument).quantity()) *
                           account.spec(payment.instrument).contractMultiplier() * payment.amount_per_unit),
                       payment.instrument);
            }
        }
        return result;
    }
private:
    static double checked(long double amount) {
        if (!std::isfinite(amount) ||
            std::abs(amount) > static_cast<long double>(std::numeric_limits<double>::max())) {
            throw std::overflow_error("Financing amount overflow");
        }
        return static_cast<double>(amount);
    }
    FinancingConfig config_;
};
