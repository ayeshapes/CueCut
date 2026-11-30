#include "cuecut/engine/money.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>

namespace cuecut::engine {

namespace {

// ---- Currency table ------------------------------------------------------------------------
//
// Active ISO 4217 currencies by exponent. Funds codes, precious metals, test codes and the
// exponent-4 currencies (CLF, UYW) are left out on purpose. A missing currency is one line to
// add here and a row in docs/specs/domain-model.md; a wrong exponent would be a silent error.

constexpr std::string_view kExponent0[] = {
    "BIF", "CLP", "DJF", "GNF", "ISK", "JPY", "KMF", "KRW", "PYG",
    "RWF", "UGX", "UYI", "VND", "VUV", "XAF", "XOF", "XPF",
};

constexpr std::string_view kExponent3[] = {
    "BHD", "IQD", "JOD", "KWD", "LYD", "OMR", "TND",
};

constexpr std::string_view kExponent2[] = {
    "AED", "AFN", "ALL", "AMD", "ANG", "AOA", "ARS", "AUD", "AWG", "AZN", "BAM", "BBD",
    "BDT", "BGN", "BMD", "BND", "BOB", "BRL", "BSD", "BTN", "BWP", "BYN", "BZD", "CAD",
    "CDF", "CHF", "CNY", "COP", "CRC", "CUP", "CVE", "CZK", "DKK", "DOP", "DZD", "EGP",
    "ERN", "ETB", "EUR", "FJD", "FKP", "GBP", "GEL", "GHS", "GIP", "GMD", "GTQ", "GYD",
    "HKD", "HNL", "HTG", "HUF", "IDR", "ILS", "INR", "IRR", "JMD", "KES", "KGS", "KHR",
    "KPW", "KYD", "KZT", "LAK", "LBP", "LKR", "LRD", "LSL", "MAD", "MDL", "MGA", "MKD",
    "MMK", "MNT", "MOP", "MRU", "MUR", "MVR", "MWK", "MXN", "MYR", "MZN", "NAD", "NGN",
    "NIO", "NOK", "NPR", "NZD", "PAB", "PEN", "PGK", "PHP", "PKR", "PLN", "QAR", "RON",
    "RSD", "RUB", "SAR", "SBD", "SCR", "SDG", "SEK", "SGD", "SHP", "SLE", "SOS", "SRD",
    "SSP", "STN", "SVC", "SYP", "SZL", "THB", "TJS", "TMT", "TOP", "TRY", "TTD", "TWD",
    "TZS", "UAH", "USD", "UYU", "UZS", "VES", "WST", "XCD", "YER", "ZAR", "ZMW", "ZWL",
};

template <std::size_t N>
bool contains(const std::string_view (&table)[N], std::string_view code) noexcept {
    return std::find(std::begin(table), std::end(table), code) != std::end(table);
}

Status money_error(std::string message, std::string context) {
    return Status::error(StatusCode::InvalidArgument, std::move(message),
                         "money: " + std::move(context));
}

std::string describe(const Money& m) {
    return std::to_string(m.minor_units()) + " " + std::string{m.currency().code()};
}

Status mixed_currencies(const Money& a, const Money& b) {
    return money_error("amounts in different currencies cannot be combined or compared",
                       describe(a) + " and " + describe(b));
}

Status overflow(const char* operation, std::string context) {
    return money_error(
        std::string{"overflow: the result of "} + operation + " does not fit in 64-bit minor units",
        std::move(context));
}

// ---- Overflow-checked int64 arithmetic (portable: no compiler builtins) ---------------------

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

bool checked_add(std::int64_t a, std::int64_t b, std::int64_t& out) noexcept {
    if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) {
        return false;
    }
    out = a + b;
    return true;
}

bool checked_sub(std::int64_t a, std::int64_t b, std::int64_t& out) noexcept {
    if ((b > 0 && a < kMin + b) || (b < 0 && a > kMax + b)) {
        return false;
    }
    out = a - b;
    return true;
}

bool checked_mul(std::int64_t a, std::int64_t b, std::int64_t& out) noexcept {
    if (a == 0 || b == 0) {
        out = 0;
        return true;
    }
    if (a > 0) {
        if (b > 0 ? a > kMax / b : b < kMin / a) {
            return false;
        }
    } else {
        if (b > 0 ? a < kMin / b : b < kMax / a) {
            return false;
        }
    }
    out = a * b;
    return true;
}

// |v| as an unsigned value; exact for the int64 minimum (2^63), which has no int64 magnitude.
std::uint64_t magnitude(std::int64_t v) noexcept {
    const auto u = static_cast<std::uint64_t>(v);
    return v < 0 ? std::uint64_t{0} - u : u;
}

}  // namespace

// ---- Currency ------------------------------------------------------------------------------

Result<Currency> Currency::create(std::string_view code) noexcept {
    const bool well_formed = code.size() == 3 && std::all_of(code.begin(), code.end(), [](char c) {
                                 return c >= 'A' && c <= 'Z';
                             });
    if (!well_formed) {
        return money_error("a currency code is exactly three letters A-Z (ISO 4217)",
                           "code=\"" + std::string{code} + "\"");
    }
    std::uint8_t exponent = 0;
    if (contains(kExponent0, code)) {
        exponent = 0;
    } else if (contains(kExponent2, code)) {
        exponent = 2;
    } else if (contains(kExponent3, code)) {
        exponent = 3;
    } else {
        return money_error(
            "unsupported currency: only ISO 4217 currencies with 0, 2 or 3 "
            "minor-unit digits are supported",
            "code=\"" + std::string{code} + "\"");
    }
    return Currency{{code[0], code[1], code[2]}, exponent};
}

// ---- Arithmetic ----------------------------------------------------------------------------

Result<Money> add(const Money& a, const Money& b) noexcept {
    if (a.currency() != b.currency()) {
        return mixed_currencies(a, b);
    }
    std::int64_t sum = 0;
    if (!checked_add(a.minor_units(), b.minor_units(), sum)) {
        return overflow("addition", describe(a) + " + " + describe(b));
    }
    return Money{sum, a.currency()};
}

Result<Money> subtract(const Money& a, const Money& b) noexcept {
    if (a.currency() != b.currency()) {
        return mixed_currencies(a, b);
    }
    std::int64_t difference = 0;
    if (!checked_sub(a.minor_units(), b.minor_units(), difference)) {
        return overflow("subtraction", describe(a) + " - " + describe(b));
    }
    return Money{difference, a.currency()};
}

Result<Money> negate(const Money& a) noexcept {
    if (a.minor_units() == kMin) {
        return overflow("negation", "-(" + describe(a) + ")");
    }
    return Money{-a.minor_units(), a.currency()};
}

Result<Money> multiply(const Money& a, std::int64_t factor) noexcept {
    std::int64_t product = 0;
    if (!checked_mul(a.minor_units(), factor, product)) {
        return overflow("multiplication", describe(a) + " * " + std::to_string(factor));
    }
    return Money{product, a.currency()};
}

Result<Money> divide(const Money& a, std::int64_t divisor, RoundingMode mode) noexcept {
    if (divisor == 0) {
        return money_error("division by zero", describe(a) + " / 0");
    }
    if (mode != RoundingMode::HalfUp) {
        return money_error("unknown rounding mode",
                           "mode=" + std::to_string(static_cast<int>(mode)));
    }
    const std::int64_t dividend = a.minor_units();
    if (dividend == kMin && divisor == -1) {
        return overflow("division", describe(a) + " / -1");
    }

    // Floor the quotient: C++ truncates toward zero, so step down when the exact quotient is
    // negative and not whole. The remainder then has the sign of the divisor (or is zero), and
    // |remainder| < |divisor|, so remainder / divisor is the fractional part, in [0, 1).
    std::int64_t quotient = dividend / divisor;
    std::int64_t remainder = dividend % divisor;
    if (remainder != 0 && ((remainder < 0) != (divisor < 0))) {
        quotient -= 1;
        remainder += divisor;
    }

    // Half up: the fraction is at least one half exactly when 2|remainder| >= |divisor|. Both
    // magnitudes are at most 2^63 and |remainder| < |divisor|, so the doubling fits in uint64.
    if (remainder != 0 && 2 * magnitude(remainder) >= magnitude(divisor)) {
        if (quotient == kMax) {
            return overflow("division", describe(a) + " / " + std::to_string(divisor));
        }
        quotient += 1;
    }
    return Money{quotient, a.currency()};
}

Result<std::strong_ordering> compare(const Money& a, const Money& b) noexcept {
    if (a.currency() != b.currency()) {
        return mixed_currencies(a, b);
    }
    return a.minor_units() <=> b.minor_units();
}

// ---- Formatting ----------------------------------------------------------------------------

std::string format_amount(const Money& amount) {
    std::uint64_t remaining = magnitude(amount.minor_units());
    const auto exponent = static_cast<std::size_t>(amount.currency().exponent());

    // Digits, least significant first.
    std::string digits;
    do {
        digits.push_back(static_cast<char>('0' + remaining % 10));
        remaining /= 10;
    } while (remaining != 0);
    // At least one digit before the point: 1 minor unit at exponent 2 is "0.01".
    while (digits.size() < exponent + 1) {
        digits.push_back('0');
    }

    std::string text;
    if (amount.minor_units() < 0) {
        text.push_back('-');
    }
    for (std::size_t i = digits.size(); i > 0; --i) {
        text.push_back(digits[i - 1]);
        if (exponent > 0 && i - 1 == exponent) {
            text.push_back('.');
        }
    }
    return text;
}

}  // namespace cuecut::engine
