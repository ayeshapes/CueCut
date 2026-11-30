#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// An ISO 4217 currency: a three-letter upper-case code and the number of minor-unit digits
// (its exponent: 0 for JPY, 2 for USD, 3 for KWD).
//
// Only currencies whose exponent is 0, 2 or 3 are supported. A code that is well formed but not
// in the table (including the few currencies with exponent 4) is rejected rather than guessed,
// because a wrong exponent would misprice and misprint money without any error.
class Currency {
public:
    // InvalidArgument unless `code` is exactly three characters A-Z and a supported currency.
    // Lower case is rejected, not normalised: the code is an identifier, not free text.
    [[nodiscard]] static Result<Currency> create(std::string_view code) noexcept;

    [[nodiscard]] std::string_view code() const noexcept { return {code_.data(), code_.size()}; }

    // Digits after the decimal point when shown: 0, 2 or 3. One major unit is 10^exponent minor
    // units.
    [[nodiscard]] int exponent() const noexcept { return exponent_; }

    friend bool operator==(const Currency&, const Currency&) noexcept = default;

private:
    constexpr Currency(std::array<char, 3> code, std::uint8_t exponent) noexcept
        : code_(code), exponent_(exponent) {}

    std::array<char, 3> code_;
    std::uint8_t exponent_;
};

// How `divide` resolves a quotient that is not a whole number of minor units.
enum class RoundingMode : std::uint8_t {
    // Round to the nearest whole minor unit; an exact tie rounds toward positive infinity.
    // 5 / 2 = 3 and -5 / 2 = -2. This is "half up" in the arithmetic sense, NOT half away from
    // zero: the two differ only for negative ties.
    HalfUp = 0,
};

// An amount of money: a signed 64-bit count of minor units (cents, paise, yen) in one currency.
// Never floating point.
//
// A Money always has a currency; there is no default-constructed or "currency-less" zero, so a
// zero can never silently take part in arithmetic with the wrong currency. `Money::zero`
// states which one.
//
// Arithmetic is by free functions that return Result<Money>: every one is overflow-checked (a
// result outside int64 is an error, never a wrapped value) and rejects mixed currencies. There
// is no implicit conversion between currencies and no operator+, which could not report either
// failure. Negative amounts are allowed (credits, differences); callers that need a
// non-negative amount check it themselves.
class Money {
public:
    constexpr Money(std::int64_t minor_units, Currency currency) noexcept
        : minor_units_(minor_units), currency_(currency) {}

    [[nodiscard]] static constexpr Money zero(Currency currency) noexcept {
        return Money{0, currency};
    }

    [[nodiscard]] constexpr std::int64_t minor_units() const noexcept { return minor_units_; }
    [[nodiscard]] constexpr const Currency& currency() const noexcept { return currency_; }

    // Value equality: same amount AND same currency. Two amounts in different currencies are
    // simply unequal here; `compare` is the ordering, and it reports that case as an error.
    friend constexpr bool operator==(const Money&, const Money&) noexcept = default;

private:
    std::int64_t minor_units_;
    Currency currency_;
};

// a + b. InvalidArgument for mixed currencies or when the sum does not fit in int64.
[[nodiscard]] Result<Money> add(const Money& a, const Money& b) noexcept;

// a - b. Same errors as `add`.
[[nodiscard]] Result<Money> subtract(const Money& a, const Money& b) noexcept;

// -a. InvalidArgument for the one amount whose negation does not fit: int64 minimum.
[[nodiscard]] Result<Money> negate(const Money& a) noexcept;

// a * factor, for example a day rate times a number of days. InvalidArgument on overflow.
[[nodiscard]] Result<Money> multiply(const Money& a, std::int64_t factor) noexcept;

// a / divisor, rounded to a whole minor unit by `mode`. InvalidArgument for a zero divisor,
// for the one quotient that does not fit (int64 minimum / -1), or for a `mode` that is not an
// enumerator. A divisor of 1 or -1 never rounds. Exact quotients are never changed by rounding.
[[nodiscard]] Result<Money> divide(const Money& a, std::int64_t divisor,
                                   RoundingMode mode) noexcept;

// The order of a and b: less, equal or greater. InvalidArgument for mixed currencies: amounts
// in different currencies have no order.
[[nodiscard]] Result<std::strong_ordering> compare(const Money& a, const Money& b) noexcept;

// The amount as a decimal string using the currency's exponent, by integer arithmetic only:
// 100 USD -> "1.00", 1 USD -> "0.01", 0 USD -> "0.00", 100 JPY -> "100", 1 KWD -> "0.001",
// -5 USD -> "-0.05". No currency code, symbol or digit grouping: those are the caller's
// presentation. Exact for every int64, including the minimum.
[[nodiscard]] std::string format_amount(const Money& amount);

}  // namespace cuecut::engine
