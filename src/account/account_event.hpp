#pragma once

#include "common/types.hpp"
#include "instrument/instrument_id.hpp"
#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>

// Signed cash income/cost, separate from commissions and trading PnL.
enum class AccountEventType { CASH_INTEREST, BORROWING_COST, SHORT_BORROW_FEE, DIVIDEND };

class AccountEvent {
public:
    AccountEvent(AccountEventType type, double amount, Date date, std::size_t bar,
                 std::optional<InstrumentIndex> instrument = std::nullopt)
        : type_(type), amount_(amount), date_(date), bar_(bar), instrument_(instrument) {
        if (!std::isfinite(amount) || amount == 0) {
            throw std::invalid_argument("Account event amount must be finite and nonzero");
        }
        switch (type) {
        case AccountEventType::CASH_INTEREST:
            if (amount < 0 || instrument) throw std::invalid_argument("Invalid cash interest");
            break;
        case AccountEventType::BORROWING_COST:
            if (amount > 0 || instrument) throw std::invalid_argument("Invalid borrowing cost");
            break;
        case AccountEventType::SHORT_BORROW_FEE:
            if (amount > 0 || !instrument) throw std::invalid_argument("Invalid short borrow fee");
            break;
        case AccountEventType::DIVIDEND:
            if (!instrument) throw std::invalid_argument("Dividend requires an instrument");
            break;
        default: throw std::invalid_argument("Unknown account event type");
        }
    }
    AccountEventType type() const noexcept { return type_; }
    double amount() const noexcept { return amount_; }
    Date date() const noexcept { return date_; }
    std::size_t barIndex() const noexcept { return bar_; }
    std::optional<InstrumentIndex> instrument() const noexcept { return instrument_; }
private:
    AccountEventType type_;
    double amount_;
    Date date_;
    std::size_t bar_;
    std::optional<InstrumentIndex> instrument_;
};
