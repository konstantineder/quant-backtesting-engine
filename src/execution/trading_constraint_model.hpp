#pragma once

#include "account/account.hpp"
#include "common/enums.hpp"
#include "order/order_rejection.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

// CASH_ONLY is long-only and fully funded, with immediate settlement.
// No buying-power reservation, broker price buffer or quantity reduction.
class TradingConstraintModel {
public:
    explicit TradingConstraintModel(TradingConstraintMode mode) : mode_(mode) {
        if (mode != TradingConstraintMode::UNRESTRICTED &&
            mode != TradingConstraintMode::CASH_ONLY) {
            throw std::invalid_argument("Unknown trading constraint mode");
        }
    }

    [[nodiscard]]
    std::optional<OrderRejectionReason> check(
        const Account& account,
        const Fill& candidate
    ) const {
        if (mode_ == TradingConstraintMode::UNRESTRICTED) {
            return std::nullopt;
        }

        const auto index = candidate.instrument();
        const double quantity = account.position(index).quantity() + candidate.quantity();
        const double cash = account.cash() + settlementCashFlow(
            account.spec(index), candidate.quantity(), candidate.price(), candidate.fee());

        // Arithmetic failures are errors, never ordinary order rejections.
        if (!std::isfinite(quantity) || !std::isfinite(cash)) {
            throw std::overflow_error("Non-finite post-trade cash or quantity");
        }
        // Strict comparisons intentionally reject even a rounding-sized deficit.
        // Short prohibition takes precedence if both economic rules are violated.
        if (quantity < 0.0) {
            return OrderRejectionReason::SHORT_SELLING_NOT_ALLOWED;
        }
        if (cash < 0.0) {
            return OrderRejectionReason::INSUFFICIENT_CASH;
        }
        return std::nullopt;
    }

private:
    TradingConstraintMode mode_;
};
