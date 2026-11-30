#include "cuecut/engine/time_model.hpp"

#include <algorithm>
#include <limits>
#include <string>

#include "cuecut/engine/range_merge.hpp"

namespace cuecut::engine {

namespace {

constexpr std::int64_t kMaxDay = std::numeric_limits<DayIdx::ValueType>::max();

}  // namespace

Result<Minute> add_minutes(Minute from, std::int32_t delta) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(from.value()) + delta;
    if (!from.valid() || sum < 0 || sum > kMinutesPerDay) {
        return Status::error(
            StatusCode::InvalidArgument,
            "minute arithmetic must start from a valid minute and stay within "
            "0..1440",
            "minute=" + std::to_string(from.value()) + ", delta=" + std::to_string(delta));
    }
    return Minute{static_cast<Minute::ValueType>(sum)};
}

Result<DayIdx> add_days(DayIdx from, std::int32_t delta) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(from.value()) + delta;
    if (!from.valid() || sum < 0 || sum > kMaxDay) {
        return Status::error(
            StatusCode::InvalidArgument,
            "day arithmetic must start from a valid day and stay between day 0 "
            "and the largest day index",
            "day=" + std::to_string(from.value()) + ", delta=" + std::to_string(delta));
    }
    return DayIdx{static_cast<DayIdx::ValueType>(sum)};
}

Result<TimeSlot> TimeSlot::create(DayIdx day, Interval span) noexcept {
    if (!day.valid()) {
        return Status::error(StatusCode::InvalidArgument, "a slot needs a valid day index",
                             "day=" + std::to_string(day.value()));
    }
    return TimeSlot{day, span};
}

Result<Interval> make_interval(std::int32_t start, std::int32_t end, const std::string& what,
                               bool allow_empty) noexcept {
    const std::string detail = "start=" + std::to_string(start) + ", end=" + std::to_string(end);
    const auto in_day = [](std::int32_t minute) { return 0 <= minute && minute <= kMinutesPerDay; };

    if (!in_day(start) || !in_day(end)) {
        return Status::error(StatusCode::InvalidArgument,
                             what + ": times must be between 0 and 1440 minutes", detail);
    }
    if (end < start) {
        return Status::error(StatusCode::InvalidArgument,
                             what +
                                 ": end time is before start time; a window cannot cross midnight "
                                 "(split it into one window per day)",
                             detail);
    }
    if (!allow_empty && start == end) {
        return Status::error(StatusCode::InvalidArgument,
                             what + ": end time equals start time; the window is empty", detail);
    }
    return Interval::create(Minute{start}, Minute{end});
}

Status check_not_empty(const Interval& interval, const std::string& what) noexcept {
    if (interval.empty()) {
        return Status::error(StatusCode::InvalidArgument,
                             what + ": end time equals start time; the window is empty",
                             "start=" + std::to_string(interval.start().value()) +
                                 ", end=" + std::to_string(interval.end().value()));
    }
    return Status{};
}

std::vector<DayRange> normalize_day_ranges(std::vector<DayRange> ranges) noexcept {
    return detail::sort_and_merge(std::move(ranges));
}

std::vector<Interval> normalize_intervals(std::vector<Interval> intervals) noexcept {
    return detail::sort_and_merge(std::move(intervals));
}

bool contains_day(const std::vector<DayRange>& normalized, DayIdx day) noexcept {
    if (!day.valid()) {
        return false;
    }
    // Ranges are sorted and disjoint, so their ends are sorted too: the only candidate is the
    // first range that ends after `day`.
    const auto range = std::lower_bound(
        normalized.begin(), normalized.end(), day,
        [](const DayRange& candidate, DayIdx target) { return candidate.end() <= target; });
    return range != normalized.end() && range->contains(day);
}

}  // namespace cuecut::engine
