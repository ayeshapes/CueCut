#pragma once

#include <compare>
#include <cstdint>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"

// Civil dates in the proleptic Gregorian calendar and their conversion to and from the day index
// (ADR 0002, ADR 0009). Pure integer arithmetic: no time zone, no daylight saving, no clock, no
// locale, no parsing or formatting. A date means the calendar day itself, and every day is one
// day index.

namespace cuecut::engine {

// Supported years. Four-digit years keep every conversion far inside 32-bit arithmetic.
inline constexpr std::int32_t kMinYear = 1;
inline constexpr std::int32_t kMaxYear = 9999;

// Gregorian rule: divisible by 4, except centuries, except multiples of 400. 1900 and 2100 are not
// leap years; 1600, 2000 and 2400 are. Defined for every integer.
[[nodiscard]] constexpr bool is_leap_year(std::int32_t year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

// 28 to 31. InvalidArgument when `month` is not in 1..12.
[[nodiscard]] Result<std::int32_t> days_in_month(std::int32_t year, std::int32_t month) noexcept;

// A real calendar date between 0001-01-01 and 9999-12-31. Always valid: create() is the only way
// to build one.
class CivilDate {
public:
    // InvalidArgument when the year is outside 1..9999, the month outside 1..12, or the day outside
    // 1..days_in_month (so 29 February exists only in leap years). The context shows the fields.
    [[nodiscard]] static Result<CivilDate> create(std::int32_t year, std::int32_t month,
                                                  std::int32_t day) noexcept;

    [[nodiscard]] constexpr std::int32_t year() const noexcept { return year_; }
    [[nodiscard]] constexpr std::int32_t month() const noexcept { return month_; }
    [[nodiscard]] constexpr std::int32_t day() const noexcept { return day_; }

    friend constexpr bool operator==(const CivilDate&, const CivilDate&) noexcept = default;
    // Chronological: year, then month, then day.
    friend constexpr std::strong_ordering operator<=>(const CivilDate&,
                                                      const CivilDate&) noexcept = default;

private:
    constexpr CivilDate(std::int32_t year, std::int32_t month, std::int32_t day) noexcept
        : year_(year), month_(month), day_(day) {}

    std::int32_t year_;
    std::int32_t month_;
    std::int32_t day_;
};

// The day index of `date` when day 0 is `production_start`: the number of calendar days from the
// start to the date. The start date is day 0 and the next calendar day is day 1.
// InvalidArgument when `date` is before `production_start` (there are no negative day indices).
[[nodiscard]] Result<DayIdx> to_day_idx(const CivilDate& production_start,
                                        const CivilDate& date) noexcept;

// The calendar date of day `day` when day 0 is `production_start`; the exact inverse of to_day_idx.
// InvalidArgument when `day` is not valid() or the date would be after 9999-12-31.
[[nodiscard]] Result<CivilDate> to_date(const CivilDate& production_start, DayIdx day) noexcept;

}  // namespace cuecut::engine
