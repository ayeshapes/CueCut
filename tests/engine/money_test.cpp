#include "cuecut/engine/money.hpp"

#include <gtest/gtest.h>

#include <compare>
#include <cstdint>
#include <limits>
#include <string>

using cuecut::engine::add;
using cuecut::engine::compare;
using cuecut::engine::Currency;
using cuecut::engine::divide;
using cuecut::engine::format_amount;
using cuecut::engine::Money;
using cuecut::engine::multiply;
using cuecut::engine::negate;
using cuecut::engine::Result;
using cuecut::engine::RoundingMode;
using cuecut::engine::StatusCode;
using cuecut::engine::subtract;

namespace {

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

Currency currency(const char* code) { return Currency::create(code).value(); }
Currency usd() { return currency("USD"); }
Currency jpy() { return currency("JPY"); }
Currency kwd() { return currency("KWD"); }

Money usd_amount(std::int64_t minor) { return Money{minor, usd()}; }

void expect_invalid(const Result<Money>& result) {
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

void expect_money(const Result<Money>& result, std::int64_t minor, const Currency& cur) {
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(result.value(), (Money{minor, cur}));
}

}  // namespace

// ---- Currency ------------------------------------------------------------------------------

TEST(Currency, ExposesCodeAndExponent) {
    EXPECT_EQ(usd().code(), "USD");
    EXPECT_EQ(usd().exponent(), 2);
    EXPECT_EQ(jpy().code(), "JPY");
    EXPECT_EQ(jpy().exponent(), 0);
    EXPECT_EQ(kwd().code(), "KWD");
    EXPECT_EQ(kwd().exponent(), 3);
    EXPECT_EQ(currency("PKR").exponent(), 2);
}

TEST(Currency, RejectsMalformedCodes) {
    for (const char* bad : {"", "US", "USDD", "usd", "Usd", "US1", "U D", "$$$", "123"}) {
        const Result<Currency> result = Currency::create(bad);
        ASSERT_FALSE(result.ok()) << "code \"" << bad << "\"";
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    }
}

TEST(Currency, RejectsWellFormedCodesThatAreNotSupported) {
    // XXX is not a currency; CLF has exponent 4, which is not supported; ABC does not exist.
    for (const char* unsupported : {"XXX", "CLF", "ABC"}) {
        const Result<Currency> result = Currency::create(unsupported);
        ASSERT_FALSE(result.ok()) << unsupported;
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    }
}

TEST(Currency, EqualityIsByCode) {
    EXPECT_EQ(usd(), currency("USD"));
    EXPECT_NE(usd(), currency("EUR"));
}

// ---- Value type ----------------------------------------------------------------------------

TEST(Money, ZeroIsZeroInTheStatedCurrency) {
    EXPECT_EQ(Money::zero(jpy()).minor_units(), 0);
    EXPECT_EQ(Money::zero(jpy()).currency(), jpy());
    EXPECT_NE(Money::zero(jpy()), Money::zero(usd()));
}

TEST(Money, EqualityNeedsTheSameAmountAndCurrency) {
    EXPECT_EQ(usd_amount(5), usd_amount(5));
    EXPECT_NE(usd_amount(5), usd_amount(6));
    EXPECT_NE(usd_amount(5), (Money{5, jpy()}));
}

// ---- add and subtract ----------------------------------------------------------------------

TEST(Money, AddsAndSubtracts) {
    expect_money(add(usd_amount(1200), usd_amount(34)), 1234, usd());
    expect_money(subtract(usd_amount(1200), usd_amount(34)), 1166, usd());
    expect_money(add(usd_amount(5), Money::zero(usd())), 5, usd());
}

TEST(Money, SubtractingCanGoNegative) {
    expect_money(subtract(usd_amount(100), usd_amount(250)), -150, usd());
}

TEST(Money, NegativeAmountsAddAndSubtract) {
    expect_money(add(usd_amount(-100), usd_amount(-50)), -150, usd());
    expect_money(add(usd_amount(-100), usd_amount(30)), -70, usd());
    expect_money(subtract(usd_amount(-100), usd_amount(-30)), -70, usd());
    expect_money(subtract(usd_amount(-100), usd_amount(30)), -130, usd());
}

TEST(Money, AddReachesTheInt64EdgesExactly) {
    expect_money(add(usd_amount(kMax - 1), usd_amount(1)), kMax, usd());
    expect_money(add(usd_amount(kMin + 1), usd_amount(-1)), kMin, usd());
    expect_money(add(usd_amount(kMax), usd_amount(kMin)), -1, usd());
}

TEST(Money, AddOverflowIsAnErrorNotAWrap) {
    expect_invalid(add(usd_amount(kMax), usd_amount(1)));
    expect_invalid(add(usd_amount(1), usd_amount(kMax)));
    expect_invalid(add(usd_amount(kMax), usd_amount(kMax)));
    expect_invalid(add(usd_amount(kMin), usd_amount(-1)));
    expect_invalid(add(usd_amount(-1), usd_amount(kMin)));
    expect_invalid(add(usd_amount(kMin), usd_amount(kMin)));
}

TEST(Money, SubtractReachesTheInt64EdgesExactly) {
    expect_money(subtract(usd_amount(kMin + 1), usd_amount(1)), kMin, usd());
    expect_money(subtract(usd_amount(kMax - 1), usd_amount(-1)), kMax, usd());
    expect_money(subtract(usd_amount(-1), usd_amount(kMax)), kMin, usd());
    expect_money(subtract(usd_amount(kMax), usd_amount(kMax)), 0, usd());
}

TEST(Money, SubtractOverflowIsAnErrorNotAWrap) {
    expect_invalid(subtract(usd_amount(kMin), usd_amount(1)));
    expect_invalid(subtract(usd_amount(kMax), usd_amount(-1)));
    expect_invalid(subtract(usd_amount(0), usd_amount(kMin)));
    expect_invalid(subtract(usd_amount(-2), usd_amount(kMax)));
    expect_invalid(subtract(usd_amount(kMax), usd_amount(kMin)));
}

// ---- negate --------------------------------------------------------------------------------

TEST(Money, Negates) {
    expect_money(negate(usd_amount(5)), -5, usd());
    expect_money(negate(usd_amount(-5)), 5, usd());
    expect_money(negate(usd_amount(0)), 0, usd());
    expect_money(negate(usd_amount(kMax)), -kMax, usd());
    expect_money(negate(usd_amount(kMin + 1)), kMax, usd());
}

TEST(Money, NegatingTheInt64MinimumOverflows) { expect_invalid(negate(usd_amount(kMin))); }

// ---- multiply ------------------------------------------------------------------------------

TEST(Money, MultipliesByAnInteger) {
    expect_money(multiply(usd_amount(500), 3), 1500, usd());  // 3 hold days at 500
    expect_money(multiply(usd_amount(500), 0), 0, usd());
    expect_money(multiply(usd_amount(0), 12345), 0, usd());
    expect_money(multiply(usd_amount(500), 1), 500, usd());
}

TEST(Money, MultipliesNegatives) {
    expect_money(multiply(usd_amount(-500), 3), -1500, usd());
    expect_money(multiply(usd_amount(500), -3), -1500, usd());
    expect_money(multiply(usd_amount(-500), -3), 1500, usd());
}

TEST(Money, MultiplyReachesTheInt64EdgesExactly) {
    expect_money(multiply(usd_amount(kMax), 1), kMax, usd());
    expect_money(multiply(usd_amount(kMax), -1), -kMax, usd());
    expect_money(multiply(usd_amount(kMin), 1), kMin, usd());
    expect_money(multiply(usd_amount(kMin), 0), 0, usd());
    expect_money(multiply(usd_amount(kMax), 0), 0, usd());
    expect_money(multiply(usd_amount(1), kMax), kMax, usd());
    expect_money(multiply(usd_amount(1), kMin), kMin, usd());
    expect_money(multiply(usd_amount(-1), kMax), -kMax, usd());
    // 2^62 * 2 = 2^63 overflows; 2^62 * -2 = -2^63 is exactly the minimum.
    constexpr std::int64_t kTwo62 = std::int64_t{1} << 62;
    expect_money(multiply(usd_amount(kTwo62), -2), kMin, usd());
    expect_money(multiply(usd_amount(-kTwo62), 2), kMin, usd());
}

TEST(Money, MultiplyOverflowIsAnErrorNotAWrap) {
    constexpr std::int64_t kTwo62 = std::int64_t{1} << 62;
    expect_invalid(multiply(usd_amount(kMax), 2));
    expect_invalid(multiply(usd_amount(kMax), -2));
    expect_invalid(multiply(usd_amount(kMin), 2));
    expect_invalid(multiply(usd_amount(2), kMin));
    expect_invalid(multiply(usd_amount(kTwo62), 2));
    expect_invalid(multiply(usd_amount(-kTwo62), -2));
    expect_invalid(multiply(usd_amount(kMax), kMax));
    expect_invalid(multiply(usd_amount(kMin), kMin));
    // The one product of the two extremes that looks harmless: min * -1 and -1 * min.
    expect_invalid(multiply(usd_amount(kMin), -1));
    expect_invalid(multiply(usd_amount(-1), kMin));
}

// ---- divide (half up) ----------------------------------------------------------------------

TEST(Money, ExactDivisionIsNotRounded) {
    expect_money(divide(usd_amount(1000), 4, RoundingMode::HalfUp), 250, usd());
    expect_money(divide(usd_amount(-1000), 4, RoundingMode::HalfUp), -250, usd());
    expect_money(divide(usd_amount(1000), -4, RoundingMode::HalfUp), -250, usd());
    expect_money(divide(usd_amount(-1000), -4, RoundingMode::HalfUp), 250, usd());
    expect_money(divide(usd_amount(0), 7, RoundingMode::HalfUp), 0, usd());
}

TEST(Money, HalfUpRoundsPositiveQuotients) {
    expect_money(divide(usd_amount(1), 3, RoundingMode::HalfUp), 0, usd());   // 0.33
    expect_money(divide(usd_amount(2), 3, RoundingMode::HalfUp), 1, usd());   // 0.67
    expect_money(divide(usd_amount(5), 2, RoundingMode::HalfUp), 3, usd());   // 2.5 tie: up
    expect_money(divide(usd_amount(7), 2, RoundingMode::HalfUp), 4, usd());   // 3.5 tie: up
    expect_money(divide(usd_amount(1), 2, RoundingMode::HalfUp), 1, usd());   // 0.5 tie: up
    expect_money(divide(usd_amount(7), 3, RoundingMode::HalfUp), 2, usd());   // 2.33
    expect_money(divide(usd_amount(8), 3, RoundingMode::HalfUp), 3, usd());   // 2.67
    expect_money(divide(usd_amount(9), 4, RoundingMode::HalfUp), 2, usd());   // 2.25
    expect_money(divide(usd_amount(11), 4, RoundingMode::HalfUp), 3, usd());  // 2.75
}

TEST(Money, HalfUpTiesGoTowardPositiveInfinityForNegativeAmounts) {
    // Half up, not half away from zero: -2.5 -> -2, -0.5 -> 0, -3.5 -> -3.
    expect_money(divide(usd_amount(-5), 2, RoundingMode::HalfUp), -2, usd());
    expect_money(divide(usd_amount(-1), 2, RoundingMode::HalfUp), 0, usd());
    expect_money(divide(usd_amount(-7), 2, RoundingMode::HalfUp), -3, usd());
}

TEST(Money, HalfUpRoundsNegativeNonTies) {
    expect_money(divide(usd_amount(-1), 3, RoundingMode::HalfUp), 0, usd());    // -0.33
    expect_money(divide(usd_amount(-2), 3, RoundingMode::HalfUp), -1, usd());   // -0.67
    expect_money(divide(usd_amount(-7), 3, RoundingMode::HalfUp), -2, usd());   // -2.33
    expect_money(divide(usd_amount(-8), 3, RoundingMode::HalfUp), -3, usd());   // -2.67
    expect_money(divide(usd_amount(-9), 4, RoundingMode::HalfUp), -2, usd());   // -2.25
    expect_money(divide(usd_amount(-11), 4, RoundingMode::HalfUp), -3, usd());  // -2.75
}

TEST(Money, HalfUpWithANegativeDivisorMatchesTheSameQuotient) {
    // The sign of the divisor changes nothing but the sign of the exact quotient.
    expect_money(divide(usd_amount(5), -2, RoundingMode::HalfUp), -2, usd());  // -2.5
    expect_money(divide(usd_amount(-5), -2, RoundingMode::HalfUp), 3, usd());  // 2.5
    expect_money(divide(usd_amount(7), -3, RoundingMode::HalfUp), -2, usd());  // -2.33
    expect_money(divide(usd_amount(8), -3, RoundingMode::HalfUp), -3, usd());  // -2.67
    expect_money(divide(usd_amount(-7), -3, RoundingMode::HalfUp), 2, usd());  // 2.33
    expect_money(divide(usd_amount(-8), -3, RoundingMode::HalfUp), 3, usd());  // 2.67
}

TEST(Money, DivideByOneAndMinusOneNeverRounds) {
    expect_money(divide(usd_amount(kMax), 1, RoundingMode::HalfUp), kMax, usd());
    expect_money(divide(usd_amount(kMin), 1, RoundingMode::HalfUp), kMin, usd());
    expect_money(divide(usd_amount(kMax), -1, RoundingMode::HalfUp), -kMax, usd());
    expect_money(divide(usd_amount(kMin + 1), -1, RoundingMode::HalfUp), kMax, usd());
}

TEST(Money, DivideAtTheInt64EdgesRoundsWithoutOverflowing) {
    // kMax = 2^63 - 1 is odd, so kMax / 2 = 2^62 - 0.5 is a tie that rounds up to 2^62.
    expect_money(divide(usd_amount(kMax), 2, RoundingMode::HalfUp), std::int64_t{1} << 62, usd());
    // kMin = -2^63 is even: exact.
    expect_money(divide(usd_amount(kMin), 2, RoundingMode::HalfUp), -(std::int64_t{1} << 62),
                 usd());
    // A divisor of kMax, kMin: quotients near 0 and 1 with huge remainders.
    expect_money(divide(usd_amount(kMax), kMax, RoundingMode::HalfUp), 1, usd());
    expect_money(divide(usd_amount(kMin), kMin, RoundingMode::HalfUp), 1, usd());
    expect_money(divide(usd_amount(kMin), kMax, RoundingMode::HalfUp), -1, usd());  // -1.0000..01
    expect_money(divide(usd_amount(kMax), kMin, RoundingMode::HalfUp), -1, usd());  // -0.9999..9
    expect_money(divide(usd_amount(1), kMin, RoundingMode::HalfUp), 0, usd());
    expect_money(divide(usd_amount(-1), kMin, RoundingMode::HalfUp), 0, usd());
    // Remainder magnitude near 2^63: 2*|r| would wrap a signed type.
    expect_money(divide(usd_amount(kMax), kMax - 1, RoundingMode::HalfUp), 1, usd());
    // kMax / 2 = 2^62 - 0.5 is the tie: one below it rounds down, one above rounds up.
    expect_money(divide(usd_amount((kMax - 1) / 2), kMax, RoundingMode::HalfUp), 0, usd());
    expect_money(divide(usd_amount((kMax - 1) / 2 + 1), kMax, RoundingMode::HalfUp), 1, usd());
}

TEST(Money, DividingTheInt64MinimumByMinusOneOverflows) {
    expect_invalid(divide(usd_amount(kMin), -1, RoundingMode::HalfUp));
}

TEST(Money, DivisionByZeroIsAnError) {
    expect_invalid(divide(usd_amount(100), 0, RoundingMode::HalfUp));
    expect_invalid(divide(usd_amount(0), 0, RoundingMode::HalfUp));
}

TEST(Money, UnknownRoundingModeIsAnError) {
    expect_invalid(divide(usd_amount(100), 3, static_cast<RoundingMode>(200)));
}

// ---- compare -------------------------------------------------------------------------------

TEST(Money, ComparesAmountsInOneCurrency) {
    EXPECT_EQ(compare(usd_amount(1), usd_amount(2)).value(), std::strong_ordering::less);
    EXPECT_EQ(compare(usd_amount(2), usd_amount(1)).value(), std::strong_ordering::greater);
    EXPECT_EQ(compare(usd_amount(2), usd_amount(2)).value(), std::strong_ordering::equal);
    EXPECT_EQ(compare(usd_amount(-3), usd_amount(-2)).value(), std::strong_ordering::less);
    EXPECT_EQ(compare(usd_amount(-1), usd_amount(0)).value(), std::strong_ordering::less);
    EXPECT_EQ(compare(usd_amount(kMin), usd_amount(kMax)).value(), std::strong_ordering::less);
    EXPECT_EQ(compare(usd_amount(kMax), usd_amount(kMin)).value(), std::strong_ordering::greater);
    EXPECT_EQ(compare(usd_amount(kMin), usd_amount(kMin)).value(), std::strong_ordering::equal);
}

// ---- mixed currencies ----------------------------------------------------------------------

TEST(Money, EveryTwoAmountOperationRejectsMixedCurrencies) {
    const Money dollars = usd_amount(100);
    const Money yen{100, jpy()};

    expect_invalid(add(dollars, yen));
    expect_invalid(subtract(dollars, yen));
    const Result<std::strong_ordering> order = compare(dollars, yen);
    ASSERT_FALSE(order.ok());
    EXPECT_EQ(order.status().code(), StatusCode::InvalidArgument);
}

TEST(Money, MixedCurrenciesAreRejectedEvenWhenTheAmountsAreZero) {
    // A zero is not a wildcard: it has a currency like any other amount.
    expect_invalid(add(Money::zero(usd()), Money::zero(jpy())));
    expect_invalid(subtract(Money::zero(usd()), Money::zero(jpy())));
    EXPECT_FALSE(compare(Money::zero(usd()), Money::zero(jpy())).ok());
}

TEST(Money, MixedCurrenciesWithTheSameExponentAreStillRejected) {
    expect_invalid(add(usd_amount(1), Money{1, currency("EUR")}));
}

TEST(Money, MixedCurrencyErrorNamesBothCurrencies) {
    const Result<Money> result = add(usd_amount(100), Money{100, jpy()});
    ASSERT_FALSE(result.ok());
    const std::string context = result.status().context().value_or("");
    EXPECT_NE(context.find("USD"), std::string::npos) << context;
    EXPECT_NE(context.find("JPY"), std::string::npos) << context;
}

TEST(Money, SingleAmountOperationsKeepTheCurrency) {
    const Money yen{100, jpy()};
    expect_money(negate(yen), -100, jpy());
    expect_money(multiply(yen, 3), 300, jpy());
    expect_money(divide(yen, 3, RoundingMode::HalfUp), 33, jpy());
}

TEST(Money, ZeroExponentCurrencyArithmeticIsInWholeUnits) {
    const Money yen{1000, jpy()};
    expect_money(add(yen, Money{1, jpy()}), 1001, jpy());
    expect_money(subtract(yen, Money{2000, jpy()}), -1000, jpy());
    expect_money(divide(Money{5, jpy()}, 2, RoundingMode::HalfUp), 3, jpy());
}

// ---- format_amount -------------------------------------------------------------------------

TEST(MoneyFormat, HundredOneAndZeroMinorUnitsWithTwoDecimals) {
    EXPECT_EQ(format_amount(usd_amount(100)), "1.00");
    EXPECT_EQ(format_amount(usd_amount(1)), "0.01");
    EXPECT_EQ(format_amount(usd_amount(0)), "0.00");
}

TEST(MoneyFormat, HundredOneAndZeroMinorUnitsWithZeroDecimals) {
    EXPECT_EQ(format_amount(Money{100, jpy()}), "100");
    EXPECT_EQ(format_amount(Money{1, jpy()}), "1");
    EXPECT_EQ(format_amount(Money{0, jpy()}), "0");
}

TEST(MoneyFormat, HundredOneAndZeroMinorUnitsWithThreeDecimals) {
    EXPECT_EQ(format_amount(Money{100, kwd()}), "0.100");
    EXPECT_EQ(format_amount(Money{1, kwd()}), "0.001");
    EXPECT_EQ(format_amount(Money{0, kwd()}), "0.000");
    EXPECT_EQ(format_amount(Money{1000, kwd()}), "1.000");
}

TEST(MoneyFormat, PadsAndPlacesThePointAtEveryLength) {
    EXPECT_EQ(format_amount(usd_amount(9)), "0.09");
    EXPECT_EQ(format_amount(usd_amount(10)), "0.10");
    EXPECT_EQ(format_amount(usd_amount(99)), "0.99");
    EXPECT_EQ(format_amount(usd_amount(101)), "1.01");
    EXPECT_EQ(format_amount(usd_amount(1234)), "12.34");
    EXPECT_EQ(format_amount(usd_amount(123456789)), "1234567.89");
    EXPECT_EQ(format_amount(Money{12, kwd()}), "0.012");
    EXPECT_EQ(format_amount(Money{1234, kwd()}), "1.234");
}

TEST(MoneyFormat, NegativeAmountsKeepTheSignOutsideTheDigits) {
    EXPECT_EQ(format_amount(usd_amount(-1)), "-0.01");
    EXPECT_EQ(format_amount(usd_amount(-100)), "-1.00");
    EXPECT_EQ(format_amount(usd_amount(-12345)), "-123.45");
    EXPECT_EQ(format_amount(Money{-100, jpy()}), "-100");
    EXPECT_EQ(format_amount(Money{-1, kwd()}), "-0.001");
}

TEST(MoneyFormat, ZeroHasNoSign) { EXPECT_EQ(format_amount(usd_amount(-0)), "0.00"); }

TEST(MoneyFormat, IsExactAtTheInt64Edges) {
    EXPECT_EQ(format_amount(usd_amount(kMax)), "92233720368547758.07");
    EXPECT_EQ(format_amount(usd_amount(kMin)), "-92233720368547758.08");
    EXPECT_EQ(format_amount(Money{kMax, jpy()}), "9223372036854775807");
    EXPECT_EQ(format_amount(Money{kMin, jpy()}), "-9223372036854775808");
    EXPECT_EQ(format_amount(Money{kMax, kwd()}), "9223372036854775.807");
    EXPECT_EQ(format_amount(Money{kMin, kwd()}), "-9223372036854775.808");
}
