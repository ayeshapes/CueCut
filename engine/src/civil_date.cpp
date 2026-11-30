#include "cuecut/engine/civil_date.hpp"

#include <array>
#include <string>

namespace cuecut::engine {

namespace {

// Days in a 400-year Gregorian cycle: 400 * 365 + 97 leap days.
constexpr std::int32_t kDaysPer400Years = 146097;
// Days from 0000-03-01 to 1970-01-01. Shifts the epoch to a 1 March so the leap day is the last
// day of the "year" and the month arithmetic below has no special case.
constexpr std::int32_t kDaysFromMarchYear0ToUnixEpoch = 719468;

constexpr std::int32_t kMarch = 3;

struct YearMonthDay {
    std::int32_t year;
    std::int32_t month;
    std::int32_t day;
};

// Days since 1970-01-01 (negative before it) of a VALID date in years 1..9999. Integer-only form of
// the standard days-from-civil algorithm: the year runs from 1 March, so month m (1 = March) starts
// (153 * m + 2) / 5 days into it.
constexpr std::int32_t days_from_civil(std::int32_t year, std::int32_t month,
                                       std::int32_t day) noexcept {
    const std::int32_t shifted_year = month < kMarch ? year - 1 : year;  // >= 0
    const std::int32_t era = shifted_year / 400;
    const std::int32_t year_of_era = shifted_year - era * 400;                          // 0..399
    const std::int32_t month_from_march = month < kMarch ? month + 9 : month - kMarch;  // 0..11
    const std::int32_t day_of_year = (153 * month_from_march + 2) / 5 + day - 1;        // 0..365
    const std::int32_t day_of_era =
        year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;  // 0..146096
    return era * kDaysPer400Years + day_of_era - kDaysFromMarchYear0ToUnixEpoch;
}

// Inverse of days_from_civil for any day count in the supported range.
constexpr YearMonthDay civil_from_days(std::int32_t days_since_epoch) noexcept {
    const std::int32_t shifted = days_since_epoch + kDaysFromMarchYear0ToUnixEpoch;  // >= 0
    const std::int32_t era = shifted / kDaysPer400Years;
    const std::int32_t day_of_era = shifted - era * kDaysPer400Years;  // 0..146096
    const std::int32_t year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) /
        365;  // 0..399
    const std::int32_t day_of_year =
        day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);  // 0..365
    const std::int32_t month_from_march = (5 * day_of_year + 2) / 153;           // 0..11
    const std::int32_t day = day_of_year - (153 * month_from_march + 2) / 5 + 1;
    const std::int32_t month =
        month_from_march < 10 ? month_from_march + kMarch : month_from_march - 9;
    const std::int32_t year = year_of_era + era * 400 + (month < kMarch ? 1 : 0);
    return {year, month, day};
}

constexpr std::int32_t kMaxSerial = days_from_civil(kMaxYear, 12, 31);

// "2028-02-29", for error contexts.
std::string iso(const CivilDate& date) {
    const auto two = [](std::int32_t n) { return (n < 10 ? "0" : "") + std::to_string(n); };
    std::string year = std::to_string(date.year());
    year.insert(0, 4 - year.size(), '0');
    return year + "-" + two(date.month()) + "-" + two(date.day());
}

std::int32_t serial(const CivilDate& date) noexcept {
    return days_from_civil(date.year(), date.month(), date.day());
}

}  // namespace

Result<std::int32_t> days_in_month(std::int32_t year, std::int32_t month) noexcept {
    constexpr std::array<std::int32_t, 12> kLengths{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return Status::error(StatusCode::InvalidArgument, "month must be between 1 and 12",
                             "month=" + std::to_string(month));
    }
    if (month == 2 && is_leap_year(year)) {
        return 29;
    }
    return kLengths[static_cast<std::size_t>(month - 1)];
}

Result<CivilDate> CivilDate::create(std::int32_t year, std::int32_t month,
                                    std::int32_t day) noexcept {
    // Built only when something is wrong, so a valid date costs no allocation.
    const auto fields = [&] {
        return "year=" + std::to_string(year) + ", month=" + std::to_string(month) +
               ", day=" + std::to_string(day);
    };
    if (year < kMinYear || year > kMaxYear) {
        return Status::error(StatusCode::InvalidArgument, "year must be between 1 and 9999",
                             fields());
    }
    const Result<std::int32_t> length = days_in_month(year, month);
    if (!length.ok()) {
        return Status::error(StatusCode::InvalidArgument, length.status().message(), fields());
    }
    if (day < 1 || day > length.value()) {
        return Status::error(StatusCode::InvalidArgument,
                             "day must be between 1 and the number of days in the month", fields());
    }
    return CivilDate{year, month, day};
}

Result<DayIdx> to_day_idx(const CivilDate& production_start, const CivilDate& date) noexcept {
    const std::int32_t offset = serial(date) - serial(production_start);  // within +-3.7 million
    if (offset < 0) {
        return Status::error(StatusCode::InvalidArgument,
                             "date is before the production start, so it has no day index",
                             "start=" + iso(production_start) + ", date=" + iso(date));
    }
    return DayIdx{offset};
}

Result<CivilDate> to_date(const CivilDate& production_start, DayIdx day) noexcept {
    if (!day.valid()) {
        return Status::error(StatusCode::InvalidArgument, "day index must be 0 or more",
                             "day=" + std::to_string(day.value()));
    }
    // 64-bit: a day index near 2^31 plus the start's serial would overflow 32 bits.
    const std::int64_t target = static_cast<std::int64_t>(serial(production_start)) + day.value();
    if (target > kMaxSerial) {
        return Status::error(
            StatusCode::InvalidArgument, "day index is beyond the last supported date, 9999-12-31",
            "start=" + iso(production_start) + ", day=" + std::to_string(day.value()));
    }
    const YearMonthDay ymd = civil_from_days(static_cast<std::int32_t>(target));
    return CivilDate::create(ymd.year, ymd.month, ymd.day);
}

}  // namespace cuecut::engine
