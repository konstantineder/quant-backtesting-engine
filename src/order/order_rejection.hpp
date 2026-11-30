#pragma once

#include "common/types.hpp"
#include "instrument/instrument_id.hpp"
#include "order/order_id.hpp"

#include <cstddef>

enum class OrderRejectionReason {
    INSUFFICIENT_CASH,
    SHORT_SELLING_NOT_ALLOWED
};

// Separate from fills: a rejection moves neither cash nor positions.
struct OrderRejection {
    OrderId order_id;
    InstrumentIndex instrument;
    Date date;
    std::size_t bar_index;
    OrderRejectionReason reason;
};
