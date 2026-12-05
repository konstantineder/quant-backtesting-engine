#include "analytics/account_valuator.hpp"

#include "volatility/flat_volatility_surface.hpp"
#include "yield_curve/flat_yield_curve.hpp"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

constexpr double kThreshold = 1e-7;
constexpr double kInitialCash = 100'000.0;

constexpr auto kAapl = InstrumentIndex{0};
constexpr auto kMsft = InstrumentIndex{1};
constexpr auto kCall = InstrumentIndex{2};

const Date kValuationDate{
    std::chrono::sys_days{std::chrono::year{2024} / 6 / 1}
};

std::uint64_t nextOrderId() {
    static std::uint64_t next = 1;
    return next++;
}

Fill fill(
    InstrumentIndex slot,
    double quantity,
    double price,
    double fee = 0.0
) {
    return Fill{
        OrderId{nextOrderId()}, slot, quantity, price, fee, kValuationDate, 0
    };
}

} // namespace

class AccountValuationTest : public ::testing::Test {
protected:
    InstrumentRegistry registry;
    PricingEngine pricer;
    AccountValuator valuator;

    void SetUp() override {
        registry.registerInstrument(Equity{"AAPL", "AAPL"});
        registry.registerInstrument(Equity{"MSFT", "MSFT"});
        // Expires on the valuation date: priced at intrinsic value, which
        // keeps the expectations independent of the Black-Scholes model.
        registry.registerInstrument(EuropeanOption{
            "AAPL-CALL", "AAPL", 100.0,
            std::chrono::sys_days{std::chrono::year{2024} / 1 / 1},
            kValuationDate, OptionType::CALL, 25.0
        });
    }

    InstrumentUniverse makeUniverse() const {
        return InstrumentUniverse{
            {
                InstrumentId{"AAPL"},
                InstrumentId{"MSFT"},
                InstrumentId{"AAPL-CALL"}
            },
            registry
        };
    }

    MarketContext makeMarket(const MarketSnapshot& snapshot) const {
        return MarketContext{
            kValuationDate,
            snapshot,
            {},
            std::make_shared<FlatYieldCurve>(0.0),
            {}
        };
    }

    MarketSnapshot makeSnapshot(
        double aapl = 120.0,
        double msft = 220.0
    ) const {
        MarketSnapshot snapshot;
        snapshot.updatePrice("AAPL", aapl);
        snapshot.updatePrice("MSFT", msft);
        return snapshot;
    }

    // Include non-trade income/cost separately from commissions.
    static void expectConsistent(
        const AccountValuation& valuation,
        const Account& account
    ) {
        EXPECT_NEAR(
            valuation.equity,
            valuation.cash + valuation.position_market_value,
            kThreshold
        );
        EXPECT_NEAR(
            valuation.net_pnl,
            valuation.realized_pnl +
                valuation.unrealized_pnl -
                valuation.total_fees + valuation.account_event_pnl,
            kThreshold
        );
        EXPECT_NEAR(
            valuation.equity - account.initialCash(),
            valuation.net_pnl,
            kThreshold
        );
    }
};

TEST_F(AccountValuationTest, FlatAccountIsWorthItsCash) {
    const InstrumentUniverse universe = makeUniverse();
    const Account account = Account::forUniverse(kInitialCash, universe);

    const MarketSnapshot snapshot = makeSnapshot();
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.cash, kInitialCash, kThreshold);
    EXPECT_NEAR(valuation.position_market_value, 0.0, kThreshold);
    EXPECT_NEAR(valuation.equity, kInitialCash, kThreshold);
    EXPECT_NEAR(valuation.realized_pnl, 0.0, kThreshold);
    EXPECT_NEAR(valuation.unrealized_pnl, 0.0, kThreshold);
    EXPECT_NEAR(valuation.net_pnl, 0.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, LongEquityIsMarkedToMarket) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.cash, kInitialCash - 1000.0, kThreshold);
    EXPECT_NEAR(valuation.position_market_value, 1200.0, kThreshold);
    EXPECT_NEAR(valuation.unrealized_pnl, 200.0, kThreshold);
    EXPECT_NEAR(valuation.equity, kInitialCash + 200.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, ShortEquityContributesNegativeMarketValue) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, -10.0, 130.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.cash, kInitialCash + 1300.0, kThreshold);
    EXPECT_NEAR(valuation.position_market_value, -1200.0, kThreshold);
    // Sold at 130, now worth 120: a 100 gain on 10 shares.
    EXPECT_NEAR(valuation.unrealized_pnl, 100.0, kThreshold);
    EXPECT_NEAR(valuation.equity, kInitialCash + 100.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, AggregatesLongAndShortAcrossInstruments) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0));
    account.applyFill(fill(kMsft, -5.0, 200.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0, 220.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    // 10 AAPL at 120 = 1200, short 5 MSFT at 220 = -1100.
    EXPECT_NEAR(valuation.position_market_value, 100.0, kThreshold);
    // +200 on AAPL, -100 on MSFT.
    EXPECT_NEAR(valuation.unrealized_pnl, 100.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, AppliesOptionContractMultiplierExactlyOnce) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);

    // 2 calls at premium 10 with multiplier 25 -> 500 paid.
    account.applyFill(fill(kCall, 2.0, 10.0));

    // Spot 120, strike 100, expiring today -> intrinsic 20 per unit.
    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.cash, kInitialCash - 500.0, kThreshold);
    // 2 * 25 * 20
    EXPECT_NEAR(valuation.position_market_value, 1000.0, kThreshold);
    // 2 * 25 * (20 - 10)
    EXPECT_NEAR(valuation.unrealized_pnl, 500.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, ClosedPositionReportsRealizedPnLOnly) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0));
    account.applyFill(fill(kAapl, -10.0, 130.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.position_market_value, 0.0, kThreshold);
    EXPECT_NEAR(valuation.unrealized_pnl, 0.0, kThreshold);
    EXPECT_NEAR(valuation.realized_pnl, 300.0, kThreshold);
    EXPECT_NEAR(valuation.equity, kInitialCash + 300.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, MixesRealizedAndUnrealizedWithFees) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 20.0, 100.0, 2.0));
    account.applyFill(fill(kAapl, -10.0, 130.0, 1.0));
    account.applyFill(fill(kMsft, 5.0, 200.0, 1.5));

    const MarketSnapshot snapshot = makeSnapshot(120.0, 220.0);
    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.realized_pnl, 300.0, kThreshold);
    // 10 AAPL from 100 to 120 plus 5 MSFT from 200 to 220.
    EXPECT_NEAR(valuation.unrealized_pnl, 300.0, kThreshold);
    EXPECT_NEAR(valuation.total_fees, 4.5, kThreshold);
    EXPECT_NEAR(valuation.net_pnl, 595.5, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, FeesAreNotCountedTwice) {
    const InstrumentUniverse universe = makeUniverse();

    Account with_fees = Account::forUniverse(kInitialCash, universe);
    with_fees.applyFill(fill(kAapl, 10.0, 100.0, 7.0));

    Account without_fees = Account::forUniverse(kInitialCash, universe);
    without_fees.applyFill(fill(kAapl, 10.0, 100.0, 0.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const MarketContext market = makeMarket(snapshot);

    const AccountValuation charged =
        valuator.evaluate(with_fees, universe, market, pricer);
    const AccountValuation free =
        valuator.evaluate(without_fees, universe, market, pricer);

    // The fee hits equity exactly once, through cash.
    EXPECT_NEAR(charged.equity, free.equity - 7.0, kThreshold);
    EXPECT_NEAR(charged.unrealized_pnl, free.unrealized_pnl, kThreshold);
    EXPECT_NEAR(charged.net_pnl, free.net_pnl - 7.0, kThreshold);
}

TEST_F(AccountValuationTest, MissingMarketDataForAHeldPositionThrows) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kMsft, 5.0, 200.0));

    MarketSnapshot snapshot;
    snapshot.updatePrice("AAPL", 120.0);

    EXPECT_THROW(
        valuator.evaluate(
            account, universe, makeMarket(snapshot), pricer
        ),
        std::out_of_range
    );
}

TEST_F(AccountValuationTest, MissingMarketDataForFlatSlotsIsIgnored) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0));

    // No MSFT price at all, but nothing is held there.
    MarketSnapshot snapshot;
    snapshot.updatePrice("AAPL", 120.0);

    const AccountValuation valuation = valuator.evaluate(
        account, universe, makeMarket(snapshot), pricer
    );

    EXPECT_NEAR(valuation.position_market_value, 1200.0, kThreshold);
    expectConsistent(valuation, account);
}

TEST_F(AccountValuationTest, RejectsMismatchedUniverse) {
    const InstrumentUniverse universe = makeUniverse();
    const Account account = Account::forUniverse(
        kInitialCash,
        InstrumentUniverse{{InstrumentId{"AAPL"}}, registry}
    );

    const MarketSnapshot snapshot = makeSnapshot();
    EXPECT_THROW(
        valuator.evaluate(
            account, universe, makeMarket(snapshot), pricer
        ),
        std::invalid_argument
    );
}

TEST_F(AccountValuationTest, PrecomputedPricesMatchDirectValuation) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0, 1.0));
    account.applyFill(fill(kCall, 2.0, 10.0));

    const MarketSnapshot snapshot = makeSnapshot(120.0);
    const MarketContext market = makeMarket(snapshot);

    std::vector<double> prices;
    valuator.priceUniverse(universe, market, pricer, prices);

    ASSERT_EQ(prices.size(), universe.size());
    EXPECT_NEAR(prices[0], 120.0, kThreshold);   // AAPL spot
    EXPECT_NEAR(prices[1], 220.0, kThreshold);   // MSFT spot
    EXPECT_NEAR(prices[2], 20.0, kThreshold);    // call intrinsic

    const AccountValuation direct =
        valuator.evaluate(account, universe, market, pricer);
    const AccountValuation cached =
        valuator.evaluateWithPrices(account, prices);

    EXPECT_NEAR(cached.equity, direct.equity, kThreshold);
    EXPECT_NEAR(
        cached.position_market_value,
        direct.position_market_value,
        kThreshold
    );
    EXPECT_NEAR(cached.unrealized_pnl, direct.unrealized_pnl, kThreshold);
    EXPECT_NEAR(cached.net_pnl, direct.net_pnl, kThreshold);
}

TEST_F(AccountValuationTest, RejectsMismatchedPriceVector) {
    const InstrumentUniverse universe = makeUniverse();
    const Account account = Account::forUniverse(kInitialCash, universe);

    const std::vector<double> too_short{120.0};
    EXPECT_THROW(
        valuator.evaluateWithPrices(account, too_short),
        std::invalid_argument
    );
}

TEST_F(AccountValuationTest, RejectsUnusablePriceForAHeldPosition) {
    const InstrumentUniverse universe = makeUniverse();
    Account account = Account::forUniverse(kInitialCash, universe);
    account.applyFill(fill(kAapl, 10.0, 100.0));

    const std::vector<double> prices{
        std::numeric_limits<double>::quiet_NaN(), 220.0, 20.0
    };

    EXPECT_THROW(
        valuator.evaluateWithPrices(account, prices),
        std::invalid_argument
    );
}

TEST_F(AccountValuationTest, OutputBufferContainsSignedValuesInUniverseOrder) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kAapl, 10, 100, 2));
    account.applyFill(fill(kMsft, -5, 200, 1));
    account.applyFill(fill(kCall, 2, 10, .5));
    const std::array prices{120.0, 220.0, 20.0};
    std::vector<double> values(3, -999);
    const auto result = valuator.evaluateWithPrices(account, prices, values);
    EXPECT_DOUBLE_EQ(values[0], 1200);
    EXPECT_DOUBLE_EQ(values[1], -1100);
    EXPECT_DOUBLE_EQ(values[2], 1000); // 2 contracts * 20 premium * multiplier 25
    EXPECT_DOUBLE_EQ(result.position_market_value, 1100);
    EXPECT_DOUBLE_EQ(result.long_market_value, 2200);
    EXPECT_DOUBLE_EQ(result.short_market_value, 1100);
    expectConsistent(result, account);
}

TEST_F(AccountValuationTest, OutputBufferDoesNotChangeValuationOrAccount) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kAapl, 10, 100, 2));
    account.applyFill(fill(kMsft, -5, 200, 1));
    account.applyEvent(AccountEvent{AccountEventType::CASH_INTEREST, 5, kValuationDate, 0});
    const std::array prices{120.0, 220.0, 20.0};
    const auto omitted = valuator.evaluateWithPrices(account, prices);
    const auto empty = valuator.evaluateWithPrices(account, prices, {});
    std::array<double, 3> buffer{};
    const auto output = valuator.evaluateWithPrices(account, prices, buffer);
    const auto direct = valuator.evaluate(account, makeUniverse(), makeMarket(makeSnapshot()), pricer);
    for (const auto* actual : {&empty, &output, &direct}) {
        EXPECT_DOUBLE_EQ(actual->cash, omitted.cash);
        EXPECT_DOUBLE_EQ(actual->position_market_value, omitted.position_market_value);
        EXPECT_DOUBLE_EQ(actual->equity, omitted.equity);
        EXPECT_DOUBLE_EQ(actual->realized_pnl, omitted.realized_pnl);
        EXPECT_DOUBLE_EQ(actual->unrealized_pnl, omitted.unrealized_pnl);
        EXPECT_DOUBLE_EQ(actual->total_fees, omitted.total_fees);
        EXPECT_DOUBLE_EQ(actual->account_event_pnl, omitted.account_event_pnl);
        EXPECT_DOUBLE_EQ(actual->net_pnl, omitted.net_pnl);
        EXPECT_DOUBLE_EQ(actual->long_market_value, omitted.long_market_value);
        EXPECT_DOUBLE_EQ(actual->short_market_value, omitted.short_market_value);
    }
    EXPECT_DOUBLE_EQ(account.cash(), kInitialCash + 2); // net zero trade notional, -3 fees, +5 income
    EXPECT_DOUBLE_EQ(account.position(kAapl).quantity(), 10);
    EXPECT_DOUBLE_EQ(account.position(kMsft).quantity(), -5);
    expectConsistent(output, account);
}

TEST_F(AccountValuationTest, FlatSlotsAreZeroedWithoutReadingInvalidPrices) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kMsft, -5, 200));
    const std::array prices{std::numeric_limits<double>::quiet_NaN(), 220.0,
                            -std::numeric_limits<double>::infinity()};
    std::array values{777.0, 777.0, 777.0};
    const auto result = valuator.evaluateWithPrices(account, prices, values);
    EXPECT_DOUBLE_EQ(values[0], 0);
    EXPECT_DOUBLE_EQ(values[1], -1100);
    EXPECT_DOUBLE_EQ(values[2], 0);
    EXPECT_DOUBLE_EQ(result.position_market_value, -1100);
}

TEST_F(AccountValuationTest, ReusedBufferClearsClosedPositionsAndUpdatesOpenOnes) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kAapl, 10, 100));
    account.applyFill(fill(kCall, 2, 10));
    std::vector<double> values(3);
    const auto* storage = values.data();
    (void)valuator.evaluateWithPrices(account, std::array{120.0, 220.0, 20.0}, values);
    EXPECT_DOUBLE_EQ(values[0], 1200);
    EXPECT_DOUBLE_EQ(values[2], 1000);
    account.applyFill(fill(kAapl, -10, 130));
    (void)valuator.evaluateWithPrices(account,
        std::array{std::numeric_limits<double>::quiet_NaN(), 220.0, 12.0}, values);
    EXPECT_DOUBLE_EQ(values[0], 0);
    EXPECT_DOUBLE_EQ(values[1], 0);
    EXPECT_DOUBLE_EQ(values[2], 600);
    account.applyFill(fill(kCall, -2, 12));
    (void)valuator.evaluateWithPrices(account, std::array{-1.0, -1.0, -1.0}, values);
    for (double value : values) EXPECT_DOUBLE_EQ(value, 0);
    EXPECT_EQ(values.data(), storage);
    EXPECT_EQ(values.size(), 3u);
}

TEST_F(AccountValuationTest, OutputSpanWritesOnlyItsBorrowedRange) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kAapl, .5, 100));
    std::array storage{111.0, -1.0, -1.0, -1.0, 222.0};
    (void)valuator.evaluateWithPrices(account, std::array{120.0, 220.0, 20.0},
                                     std::span<double>{storage}.subspan(1, 3));
    EXPECT_DOUBLE_EQ(storage[0], 111);
    EXPECT_DOUBLE_EQ(storage[1], 60);
    EXPECT_DOUBLE_EQ(storage[2], 0);
    EXPECT_DOUBLE_EQ(storage[3], 0);
    EXPECT_DOUBLE_EQ(storage[4], 222);
}

TEST_F(AccountValuationTest, RejectsEachIncorrectBufferSizeBeforeWriting) {
    const Account account = Account::forUniverse(kInitialCash, makeUniverse());
    // Cover each independently invalid dimension, both invalid together, and
    // both too-short/too-long buffers. A conjunction would miss several cases.
    for (std::size_t price_size : {2u, 3u, 4u}) {
        for (std::size_t output_size : {2u, 3u, 4u}) {
            if (price_size == 3 && output_size == 3) continue;
            SCOPED_TRACE(::testing::Message() << "prices=" << price_size << ", output=" << output_size);
            const std::vector<double> prices(price_size, 100);
            std::vector<double> output(output_size, 777);
            EXPECT_THROW((void)valuator.evaluateWithPrices(account, prices, output),
                         std::invalid_argument);
            for (double value : output) EXPECT_DOUBLE_EQ(value, 777);
        }
    }
    for (std::size_t price_size : {2u, 4u}) {
        EXPECT_THROW((void)valuator.evaluateWithPrices(account, std::vector<double>(price_size), {}),
                     std::invalid_argument);
    }
}

TEST_F(AccountValuationTest, OutputBufferPreservesHeldPriceValidation) {
    Account account = Account::forUniverse(kInitialCash, makeUniverse());
    account.applyFill(fill(kAapl, 10, 100));
    for (double bad : {-1.0, std::numeric_limits<double>::quiet_NaN(),
                       std::numeric_limits<double>::infinity()}) {
        const std::array prices{bad, 220.0, 20.0};
        std::array<double, 3> output{};
        EXPECT_THROW((void)valuator.evaluateWithPrices(account, prices, output), std::invalid_argument);
    }
    EXPECT_DOUBLE_EQ(account.position(kAapl).quantity(), 10);
    EXPECT_DOUBLE_EQ(account.cash(), kInitialCash - 1000);
}
