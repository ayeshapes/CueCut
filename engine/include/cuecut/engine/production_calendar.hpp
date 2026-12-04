#pragma once

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine {

// Day of the week. Values are fixed: Monday is 0, Sunday is 6.
enum class Weekday : std::uint8_t {
    Monday = 0,
    Tuesday = 1,
    Wednesday = 2,
    Thursday = 3,
    Friday = 4,
    Saturday = 5,
    Sunday = 6,
};

// "Monday", "Tuesday", ... "Unknown" for a value outside the enum.
[[nodiscard]] std::string_view weekday_name(Weekday weekday) noexcept;

// The hours worked on a weekday. Listing a weekday makes it a working weekday;
// leaving it out makes it a day off.
struct WeekdayHours {
    Weekday weekday = Weekday::Monday;
    Interval hours;  // non-empty, within one day
};

// One specific day that is worked although its weekday is normally off (or
// worked on different hours from its weekday).
struct ExceptionalWorkingDay {
    DayIdx day;
    Interval hours;  // non-empty, within one day
};

// A meal break the crew must take. The break may START at any minute from
// `earliest_start` to `latest_start` (both inclusive) and lasts `length_minutes`.
// Where exactly it falls is a scheduling decision; the calendar only knows how
// much working time it removes.
struct MealBreak {
    std::int32_t earliest_start = 0;
    std::int32_t latest_start = 0;
    std::int32_t length_minutes = 0;
};

// Extra time around the work itself, in minutes. Carried for the scheduler and
// the validator (later tickets); the calendar's own queries do not use them.
struct SetupBuffers {
    // Setup time to assume for a location that states none (Location::stated_setup_minutes()).
    std::int32_t setup_minutes = 0;
    // Gap between one scene and the next.
    std::int32_t transition_minutes = 0;
};

// Sunrise and sunset, in minutes of the day, for a range of days. The light lasts
// from `daylight.start()` (sunrise) to `daylight.end()` (sunset), so
// 0 <= sunrise < sunset <= 1440; ProductionCalendar::create rejects an empty
// interval. The range is non-empty and half-open, like every DayRange. A
// DaylightWindow rule (scene.hpp) is applied to this interval; this type only
// carries the data. See ADR 0019.
struct DaylightPeriod {
    DayRange days;
    Interval daylight;
};

// When the company works. Days are project-relative (DayIdx, day 0 = project
// start; ADR 0002). The engine knows no dates, so the weekday of day 0 is part
// of the input: the boundary (importer, API) derives it from the project's
// start date.
//
// A day is a working day when
//   1. it is not in `non_working_dates`, AND
//   2. it is an exceptional working day, OR its weekday has hours.
// Exceptional working days override their weekday, including its hours.
// Every window lies within one day and never crosses midnight; a night shoot is
// out of scope for the MVP (docs/specs/domain-model.md).
class ProductionCalendar {
public:
    struct Spec {
        Weekday day_zero_weekday = Weekday::Monday;
        std::vector<WeekdayHours> weekly_hours;   // at most one entry per weekday
        std::vector<DayRange> non_working_dates;  // any order, may overlap; normalized
        std::vector<ExceptionalWorkingDay> exceptional_working_days;  // one entry per day
        std::vector<MealBreak> meal_breaks;                           // apply on every working day
        // Cap on net working minutes in one day. Unset = no cap.
        std::optional<std::int32_t> max_daily_working_minutes;
        // Minutes that may be worked past a day's regular end. Carried data.
        std::int32_t overtime_limit_minutes = 0;
        // Minimum rest between the end of one working day and the start of the
        // next. Carried data.
        std::int32_t min_turnaround_minutes = 0;
        SetupBuffers buffers;
        // Sunrise and sunset by day range. Optional: empty means the calendar has no
        // daylight data. Any order; ranges must not overlap (they may touch). Days
        // not covered by a range have no daylight data.
        std::vector<DaylightPeriod> daylight_periods;
    };

    // InvalidArgument, with a message that names the problem, when: the weekday
    // of day 0 is not a Weekday; a weekday is listed twice; any working hours
    // end at or before they start, or leave the day; an exceptional day is not a
    // valid day, is listed twice, or is also a non-working date; a non-working
    // range is invalid; a meal break is malformed; a limit or buffer is outside
    // its range (0..1440 minutes; the daily cap 1..1440); a daylight period has
    // no days or its sunrise is not before its sunset; two daylight periods
    // share a day.
    [[nodiscard]] static Result<ProductionCalendar> create(Spec spec) noexcept;

    [[nodiscard]] Weekday day_zero_weekday() const noexcept { return day_zero_weekday_; }
    // Sorted by weekday.
    [[nodiscard]] const std::vector<WeekdayHours>& weekly_hours() const noexcept {
        return weekly_hours_;
    }
    // Normalized: sorted, merged, non-overlapping.
    [[nodiscard]] const std::vector<DayRange>& non_working_dates() const noexcept {
        return non_working_dates_;
    }
    // Sorted by day.
    [[nodiscard]] const std::vector<ExceptionalWorkingDay>& exceptional_working_days()
        const noexcept {
        return exceptional_working_days_;
    }
    // Sorted by earliest start, then latest start, then length.
    [[nodiscard]] const std::vector<MealBreak>& meal_breaks() const noexcept {
        return meal_breaks_;
    }
    [[nodiscard]] const std::optional<std::int32_t>& max_daily_working_minutes() const noexcept {
        return max_daily_working_minutes_;
    }
    [[nodiscard]] std::int32_t overtime_limit_minutes() const noexcept {
        return overtime_limit_minutes_;
    }
    [[nodiscard]] std::int32_t min_turnaround_minutes() const noexcept {
        return min_turnaround_minutes_;
    }
    [[nodiscard]] const SetupBuffers& buffers() const noexcept { return buffers_; }
    // Sorted by first day; never overlapping.
    [[nodiscard]] const std::vector<DaylightPeriod>& daylight_periods() const noexcept {
        return daylight_periods_;
    }

    // Sunrise to sunset of `day` as one interval [sunrise, sunset), or nothing when
    // no daylight period covers it or the day is invalid. Any valid day has
    // daylight, whether or not the company works that day.
    [[nodiscard]] std::optional<Interval> daylight_for_day(DayIdx day) const noexcept;

    // Weekday of `day`. Nothing for an invalid day.
    [[nodiscard]] std::optional<Weekday> weekday_of(DayIdx day) const noexcept;

    // True when the company works on `day`. An invalid day is never a working day.
    [[nodiscard]] bool is_working_day(DayIdx day) const noexcept;

    // The working hours of `day`: one window, the day's full hours. Empty for a
    // non-working or invalid day. Meal breaks are NOT cut out, because where a
    // meal falls inside its start window is the scheduler's choice; they only
    // reduce day_capacity_minutes. A vector so that a later ticket can split the
    // day without changing this signature.
    [[nodiscard]] std::vector<Interval> windows_for_day(DayIdx day) const;

    // Minutes of work available on `day`: the working hours, minus meal breaks,
    // capped by max_daily_working_minutes when set. 0 for a non-working or
    // invalid day. Overtime is not included.
    //
    // A meal break is taken on a day when it can be placed completely inside that
    // day's hours: starting within its start window, no earlier than the day
    // starts, no earlier than the previous meal ends, and ending by the day's
    // end. Meals are tried in the order of meal_breaks() and placed as early as
    // possible; one that cannot be placed is not taken that day (a short day
    // has no lunch). The result is never negative.
    [[nodiscard]] std::int32_t day_capacity_minutes(DayIdx day) const noexcept;

    // Total minutes of the meal breaks taken on `day` (see day_capacity_minutes).
    // 0 for a non-working or invalid day.
    [[nodiscard]] std::int32_t meal_minutes_for_day(DayIdx day) const noexcept;

    // The working days in [from, to), in increasing order. The range is
    // half-open like DayRange: `to` is not included. Empty when from == to.
    // InvalidArgument when `from` or `to` is not a valid day or `to` is before
    // `from`.
    [[nodiscard]] Result<std::vector<DayIdx>> list_working_days(DayIdx from,
                                                                DayIdx to) const noexcept;

private:
    ProductionCalendar(const Spec& spec, std::vector<WeekdayHours> weekly_hours,
                       std::vector<DayRange> non_working_dates,
                       std::vector<ExceptionalWorkingDay> exceptional_working_days,
                       std::vector<MealBreak> meal_breaks,
                       std::vector<DaylightPeriod> daylight_periods);

    // The hours of `day` after applying exceptions, or nothing when not worked.
    [[nodiscard]] std::optional<Interval> hours_for_day(DayIdx day) const noexcept;

    Weekday day_zero_weekday_;
    std::vector<WeekdayHours> weekly_hours_;
    std::vector<DayRange> non_working_dates_;
    std::vector<ExceptionalWorkingDay> exceptional_working_days_;
    std::vector<MealBreak> meal_breaks_;
    std::optional<std::int32_t> max_daily_working_minutes_;
    std::int32_t overtime_limit_minutes_;
    std::int32_t min_turnaround_minutes_;
    SetupBuffers buffers_;
    std::vector<DaylightPeriod> daylight_periods_;
};

}  // namespace cuecut::engine
