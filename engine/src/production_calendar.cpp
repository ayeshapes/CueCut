#include "cuecut/engine/production_calendar.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <tuple>
#include <utility>

namespace cuecut::engine {

namespace {

Status invalid_calendar(std::string message, const std::string& detail) {
    std::string context = "production calendar";
    if (!detail.empty()) {
        context += ": ";
        context += detail;
    }
    return Status::error(StatusCode::InvalidArgument, std::move(message), std::move(context));
}

// The error of a failed window check, re-contexted to the calendar. The window
// message already names the window ("Monday working hours: ...").
Status calendar_window_error(const Status& status, const std::string& where) {
    return invalid_calendar(status.message(), where + ": " + status.context().value_or(""));
}

bool is_known(Weekday weekday) noexcept {
    return static_cast<std::uint8_t>(weekday) <= static_cast<std::uint8_t>(Weekday::Sunday);
}

Status check_weekly_hours(const std::vector<WeekdayHours>& weekly_hours) {
    std::vector<Weekday> seen;
    for (const WeekdayHours& entry : weekly_hours) {
        if (!is_known(entry.weekday)) {
            return invalid_calendar("weekday must be Monday to Sunday",
                                    "weekday=" + std::to_string(static_cast<int>(entry.weekday)));
        }
        const std::string name{weekday_name(entry.weekday)};
        if (std::find(seen.begin(), seen.end(), entry.weekday) != seen.end()) {
            return invalid_calendar("weekday must not be listed twice", "weekday=" + name);
        }
        seen.push_back(entry.weekday);
        const Status window = check_not_empty(entry.hours, name + " working hours");
        if (!window.ok()) {
            return calendar_window_error(window, "weekday=" + name);
        }
    }
    return Status{};
}

Status check_exceptional_days(const std::vector<ExceptionalWorkingDay>& days,
                              const std::vector<DayRange>& non_working) {
    std::vector<DayIdx> seen;
    for (const ExceptionalWorkingDay& entry : days) {
        const std::string day = std::to_string(entry.day.value());
        if (!entry.day.valid()) {
            return invalid_calendar("exceptional working day must be a valid day", "day=" + day);
        }
        if (std::find(seen.begin(), seen.end(), entry.day) != seen.end()) {
            return invalid_calendar("exceptional working day must not be listed twice",
                                    "day=" + day);
        }
        seen.push_back(entry.day);
        if (contains_day(non_working, entry.day)) {
            return invalid_calendar(
                "exceptional working day is also a non-working date; remove it from one of them",
                "day=" + day);
        }
        const Status window =
            check_not_empty(entry.hours, "exceptional working hours on day " + day);
        if (!window.ok()) {
            return calendar_window_error(window, "day=" + day);
        }
    }
    return Status{};
}

Status check_meal_breaks(const std::vector<MealBreak>& meals) {
    for (std::size_t i = 0; i < meals.size(); ++i) {
        const MealBreak& meal = meals[i];
        const std::string where = "meal_breaks[" + std::to_string(i) + "]";
        const std::string detail = where +
                                   ": earliest_start=" + std::to_string(meal.earliest_start) +
                                   ", latest_start=" + std::to_string(meal.latest_start) +
                                   ", length_minutes=" + std::to_string(meal.length_minutes);
        if (meal.earliest_start < 0 || meal.earliest_start > kMinutesPerDay ||
            meal.latest_start < 0 || meal.latest_start > kMinutesPerDay) {
            return invalid_calendar("meal break start times must be between 0 and 1440 minutes",
                                    detail);
        }
        if (meal.latest_start < meal.earliest_start) {
            return invalid_calendar("meal break latest start is before its earliest start", detail);
        }
        if (meal.length_minutes <= 0) {
            return invalid_calendar("meal break length must be positive", detail);
        }
        if (meal.length_minutes > kMinutesPerDay ||
            meal.latest_start + meal.length_minutes > kMinutesPerDay) {
            return invalid_calendar("meal break must end by midnight (latest start + length)",
                                    detail);
        }
    }
    return Status{};
}

Status check_minutes(std::int32_t value, std::int32_t min, const char* name) {
    if (value < min || value > kMinutesPerDay) {
        return invalid_calendar(
            std::string(name) + " must be between " + std::to_string(min) + " and 1440 minutes",
            std::string(name) + "=" + std::to_string(value));
    }
    return Status{};
}

Status check_limits(const ProductionCalendar::Spec& spec) {
    if (spec.max_daily_working_minutes.has_value()) {
        Status status =
            check_minutes(*spec.max_daily_working_minutes, 1, "maximum daily working minutes");
        if (!status.ok()) {
            return status;
        }
    }
    const std::array<std::pair<std::int32_t, const char*>, 4> limits{{
        {spec.overtime_limit_minutes, "overtime limit"},
        {spec.min_turnaround_minutes, "minimum turnaround"},
        {spec.buffers.setup_minutes, "setup buffer"},
        {spec.buffers.transition_minutes, "transition buffer"},
    }};
    for (const auto& [value, name] : limits) {
        Status status = check_minutes(value, 0, name);
        if (!status.ok()) {
            return status;
        }
    }
    return Status{};
}

std::string days_text(const DayRange& range) {
    return "days " + std::to_string(range.start().value()) + " to " +
           std::to_string(range.end().value());
}

// Every period has days and a non-empty interval; no two share a day. Sorts `periods` by
// first day (the periods are non-empty, so two with the same first day overlap).
Status check_daylight_periods(std::vector<DaylightPeriod>& periods) {
    for (const DaylightPeriod& period : periods) {
        if (period.days.empty()) {
            return invalid_calendar("daylight period must cover at least one day",
                                    days_text(period.days));
        }
        const std::string what = "daylight on " + days_text(period.days);
        const Status window = check_not_empty(period.daylight, what);
        if (!window.ok()) {
            return calendar_window_error(window, days_text(period.days));
        }
    }
    std::sort(periods.begin(), periods.end(),
              [](const DaylightPeriod& a, const DaylightPeriod& b) { return a.days < b.days; });
    for (std::size_t i = 1; i < periods.size(); ++i) {
        if (periods[i - 1].days.overlaps(periods[i].days)) {
            return invalid_calendar(
                "daylight periods must not overlap",
                days_text(periods[i - 1].days) + " and " + days_text(periods[i].days));
        }
    }
    return Status{};
}

// Which meal breaks are taken inside `hours`, as the windows they occupy, using
// the rule documented on ProductionCalendar::day_capacity_minutes. `meals` is
// already sorted, so the result does not depend on input order.
std::int32_t taken_meal_minutes(const std::vector<MealBreak>& meals,
                                const Interval& hours) noexcept {
    std::int32_t cursor = hours.start().value();
    std::int32_t total = 0;
    for (const MealBreak& meal : meals) {
        const std::int32_t start = std::max(meal.earliest_start, cursor);
        if (start <= meal.latest_start && start + meal.length_minutes <= hours.end().value()) {
            cursor = start + meal.length_minutes;
            total += meal.length_minutes;
        }
    }
    return total;
}

}  // namespace

std::string_view weekday_name(Weekday weekday) noexcept {
    switch (weekday) {
        case Weekday::Monday:
            return "Monday";
        case Weekday::Tuesday:
            return "Tuesday";
        case Weekday::Wednesday:
            return "Wednesday";
        case Weekday::Thursday:
            return "Thursday";
        case Weekday::Friday:
            return "Friday";
        case Weekday::Saturday:
            return "Saturday";
        case Weekday::Sunday:
            return "Sunday";
    }
    return "Unknown";
}

ProductionCalendar::ProductionCalendar(const Spec& spec, std::vector<WeekdayHours> weekly_hours,
                                       std::vector<DayRange> non_working_dates,
                                       std::vector<ExceptionalWorkingDay> exceptional_working_days,
                                       std::vector<MealBreak> meal_breaks,
                                       std::vector<DaylightPeriod> daylight_periods)
    : day_zero_weekday_(spec.day_zero_weekday),
      weekly_hours_(std::move(weekly_hours)),
      non_working_dates_(std::move(non_working_dates)),
      exceptional_working_days_(std::move(exceptional_working_days)),
      meal_breaks_(std::move(meal_breaks)),
      max_daily_working_minutes_(spec.max_daily_working_minutes),
      overtime_limit_minutes_(spec.overtime_limit_minutes),
      min_turnaround_minutes_(spec.min_turnaround_minutes),
      buffers_(spec.buffers),
      daylight_periods_(std::move(daylight_periods)) {}

Result<ProductionCalendar> ProductionCalendar::create(Spec spec) noexcept {
    if (!is_known(spec.day_zero_weekday)) {
        return invalid_calendar(
            "weekday of day 0 must be Monday to Sunday",
            "day_zero_weekday=" + std::to_string(static_cast<int>(spec.day_zero_weekday)));
    }
    if (Status status = check_weekly_hours(spec.weekly_hours); !status.ok()) {
        return status;
    }
    // A DayRange is valid by construction, so normalizing cannot fail.
    std::vector<DayRange> non_working = normalize_day_ranges(spec.non_working_dates);
    if (Status status = check_exceptional_days(spec.exceptional_working_days, non_working);
        !status.ok()) {
        return status;
    }
    if (Status status = check_meal_breaks(spec.meal_breaks); !status.ok()) {
        return status;
    }
    if (Status status = check_limits(spec); !status.ok()) {
        return status;
    }
    std::vector<DaylightPeriod> daylight = std::move(spec.daylight_periods);
    if (Status status = check_daylight_periods(daylight); !status.ok()) {
        return status;
    }

    // Canonical order, so queries and accessors never depend on input order.
    std::vector<WeekdayHours> weekly = std::move(spec.weekly_hours);
    std::sort(weekly.begin(), weekly.end(),
              [](const WeekdayHours& a, const WeekdayHours& b) { return a.weekday < b.weekday; });
    std::vector<ExceptionalWorkingDay> exceptional = std::move(spec.exceptional_working_days);
    std::sort(exceptional.begin(), exceptional.end(),
              [](const ExceptionalWorkingDay& a, const ExceptionalWorkingDay& b) {
                  return a.day < b.day;
              });
    std::vector<MealBreak> meals = std::move(spec.meal_breaks);
    std::sort(meals.begin(), meals.end(), [](const MealBreak& a, const MealBreak& b) {
        return std::tie(a.earliest_start, a.latest_start, a.length_minutes) <
               std::tie(b.earliest_start, b.latest_start, b.length_minutes);
    });

    return ProductionCalendar{spec,
                              std::move(weekly),
                              std::move(non_working),
                              std::move(exceptional),
                              std::move(meals),
                              std::move(daylight)};
}

std::optional<Weekday> ProductionCalendar::weekday_of(DayIdx day) const noexcept {
    if (!day.valid()) {
        return std::nullopt;
    }
    // 64-bit: day 2^31 - 1 plus the offset of day 0 must not overflow.
    const std::int64_t index =
        (static_cast<std::int64_t>(day_zero_weekday_) + static_cast<std::int64_t>(day.value())) % 7;
    return static_cast<Weekday>(index);
}

std::optional<Interval> ProductionCalendar::daylight_for_day(DayIdx day) const noexcept {
    if (!day.valid()) {
        return std::nullopt;
    }
    // The last period starting at or before `day`; periods do not overlap, so it is the only
    // candidate.
    const auto after = std::upper_bound(
        daylight_periods_.begin(), daylight_periods_.end(), day,
        [](DayIdx target, const DaylightPeriod& entry) { return target < entry.days.start(); });
    if (after == daylight_periods_.begin()) {
        return std::nullopt;
    }
    const DaylightPeriod& candidate = *(after - 1);
    return candidate.days.contains(day) ? std::optional<Interval>{candidate.daylight}
                                        : std::nullopt;
}

std::optional<Interval> ProductionCalendar::hours_for_day(DayIdx day) const noexcept {
    if (!day.valid() || contains_day(non_working_dates_, day)) {
        return std::nullopt;
    }
    const auto exceptional = std::lower_bound(
        exceptional_working_days_.begin(), exceptional_working_days_.end(), day,
        [](const ExceptionalWorkingDay& entry, DayIdx target) { return entry.day < target; });
    if (exceptional != exceptional_working_days_.end() && exceptional->day == day) {
        return exceptional->hours;
    }
    const std::optional<Weekday> weekday = weekday_of(day);
    if (!weekday.has_value()) {
        return std::nullopt;
    }
    const auto regular =
        std::find_if(weekly_hours_.begin(), weekly_hours_.end(),
                     [weekday](const WeekdayHours& entry) { return entry.weekday == *weekday; });
    if (regular == weekly_hours_.end()) {
        return std::nullopt;
    }
    return regular->hours;
}

bool ProductionCalendar::is_working_day(DayIdx day) const noexcept {
    return hours_for_day(day).has_value();
}

std::vector<Interval> ProductionCalendar::windows_for_day(DayIdx day) const {
    const std::optional<Interval> hours = hours_for_day(day);
    if (!hours.has_value()) {
        return {};
    }
    return {*hours};
}

std::int32_t ProductionCalendar::meal_minutes_for_day(DayIdx day) const noexcept {
    const std::optional<Interval> hours = hours_for_day(day);
    return hours.has_value() ? taken_meal_minutes(meal_breaks_, *hours) : 0;
}

std::int32_t ProductionCalendar::day_capacity_minutes(DayIdx day) const noexcept {
    const std::optional<Interval> hours = hours_for_day(day);
    if (!hours.has_value()) {
        return 0;
    }
    std::int32_t capacity = hours->length() - taken_meal_minutes(meal_breaks_, *hours);
    if (max_daily_working_minutes_.has_value()) {
        capacity = std::min(capacity, *max_daily_working_minutes_);
    }
    return capacity;
}

Result<std::vector<DayIdx>> ProductionCalendar::list_working_days(DayIdx from,
                                                                  DayIdx to) const noexcept {
    if (!from.valid() || !to.valid() || to < from) {
        return invalid_calendar(
            "working day range must satisfy 0 <= from <= to",
            "from=" + std::to_string(from.value()) + ", to=" + std::to_string(to.value()));
    }
    std::vector<DayIdx> days;
    for (std::int32_t day = from.value(); day < to.value(); ++day) {
        if (is_working_day(DayIdx{day})) {
            days.emplace_back(day);
        }
    }
    return days;
}

}  // namespace cuecut::engine
