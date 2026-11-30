#pragma once
#include "common/types.hpp"
#include "instrument/instrument_id.hpp"
#include <vector>

// Cash adjustment at the configured date's open for the carried position.
// This models entitlement and payment on the same date, without tax/FX.
struct DividendPayment {
    InstrumentIndex instrument;
    Date date;
    double amount_per_unit;
};

struct FinancingConfig {
    // Decimal annual rates: 0.05 means 5%. All must be finite/nonnegative.
    double cash_interest_rate = 0.0;
    double borrowing_rate = 0.0;
    // Equity shorts only; options do not incur a stock-lending fee.
    double short_borrow_rate = 0.0;
    double day_count_basis = 365.0;
    std::vector<DividendPayment> dividends;
};
