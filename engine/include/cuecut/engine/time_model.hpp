#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"

// The time model (ADR 0002, docs/specs/domain-model.md "Time model"): integer minutes since
// midnight, a day index from the production start, and half-open ranges over both. No float or
// double anywhere. Calendar dates are in civil_date.hpp.

namespace cuecut::engine {

// Minutes in a day. Every day is exactly 1440 minutes (ADR 0002).
inline constexpr std::int32_t kMinutesPerDay = 1440;

// A minute of one day: minutes since midnight. 540 is 09:00. Strongly typed, so a Minute is never
// an int, a duration or a DayIdx by accident; construction from an integer is explicit.
//
// Valid is 0..1440. 0..1439 are the minutes of the day; 1440 is the midnight that ENDS the day
// (the same instant as minute 0 of the next day). It is valid so that a half-open interval can run
// to the end of the day, [1320, 1440); no interval contains the minute 1440 itself.
// A default-constructed Minute is invalid (-1), like a default Idx.
class Minute {
public:
    using ValueType = std::int32_t;

    constexpr Minute() noexcept = default;
    constexpr explicit Minute(ValueType value) noexcept : value_(value) {}

    [[nodiscard]] static constexpr Minute midnight() noexcept { return Minute{0}; }
    [[nodiscard]] static constexpr Minute end_of_day() noexcept { return Minute{kMinutesPerDay}; }

    [[nodiscard]] constexpr ValueType value() const noexcept { return value_; }
    // 0 <= value <= 1440.
    [[nodiscard]] constexpr bool valid() const noexcept {
        return 0 <= value_ && value_ <= kMinutesPerDay;
    }

    friend constexpr bool operator==(Minute, Minute) noexcept = default;
    friend constexpr std::strong_ordering operator<=>(Minute, Minute) noexcept = default;

private:
    ValueType value_ = -1;
};

// The minute `delta` minutes after `from` (before it when delta is negative). InvalidArgument when
// `from` is not valid() or the result is outside 0..1440. Computed in 64 bits, so no delta can
// wrap.
[[nodiscard]] Result<Minute> add_minutes(Minute from, std::int32_t delta) noexcept;

// The day `delta` days after `from` (before it when delta is negative). InvalidArgument when
// `from` is not valid, or the result is before day 0 or beyond the largest day index (2^31 - 1).
[[nodiscard]] Result<DayIdx> add_days(DayIdx from, std::int32_t delta) noexcept;

namespace detail {

// What the half-open range of a Point type is called in error messages.
template <typename Point>
struct RangeUnit;

template <>
struct RangeUnit<Minute> {
    static constexpr std::string_view kRule =
        "minute interval must satisfy 0 <= start <= end <= 1440";
};

template <>
struct RangeUnit<DayIdx> {
    static constexpr std::string_view kRule = "day range must satisfy 0 <= start <= end";
};

}  // namespace detail

// A half-open range [start, end) over valid() points: start is in the range, end is not. Always
// valid: create() is the only way to build one, so every helper below is total and cannot fail.
//
//   - an EMPTY range (start == end) contains nothing, overlaps nothing, touches nothing and has
//     an empty intersection with everything, itself included;
//   - ranges that only TOUCH ([10,20) and [20,30)) do not overlap; they are adjacent.
//
// Use the aliases Interval (minutes within one day) and DayRange (days).
template <typename Point>
class HalfOpenRange {
public:
    // InvalidArgument unless both bounds are valid() and start <= end.
    [[nodiscard]] static Result<HalfOpenRange> create(Point start, Point end) noexcept {
        if (!start.valid() || !end.valid() || end < start) {
            return Status::error(
                StatusCode::InvalidArgument, std::string(detail::RangeUnit<Point>::kRule),
                "start=" + std::to_string(start.value()) + ", end=" + std::to_string(end.value()));
        }
        return HalfOpenRange{start, end};
    }

    [[nodiscard]] constexpr Point start() const noexcept { return start_; }
    [[nodiscard]] constexpr Point end() const noexcept { return end_; }
    [[nodiscard]] constexpr bool empty() const noexcept { return start_ == end_; }
    // end - start, in minutes or days. Never overflows: both bounds are >= 0.
    [[nodiscard]] constexpr std::int32_t length() const noexcept {
        return end_.value() - start_.value();
    }

    // start <= point < end. False for any point outside the range, valid or not.
    [[nodiscard]] constexpr bool contains(Point point) const noexcept {
        return start_ <= point && point < end_;
    }
    // `other` is non-empty and lies entirely inside this range. An empty `other` is not contained:
    // it names nothing (the same answer as Location::is_permitted for an empty window).
    [[nodiscard]] constexpr bool contains(const HalfOpenRange& other) const noexcept {
        return !other.empty() && start_ <= other.start_ && other.end_ <= end_;
    }
    // The ranges share at least one point.
    [[nodiscard]] constexpr bool overlaps(const HalfOpenRange& other) const noexcept {
        return std::max(start_, other.start_) < std::min(end_, other.end_);
    }
    // Both are non-empty and one ends exactly where the other starts: no gap, no overlap.
    [[nodiscard]] constexpr bool adjacent_to(const HalfOpenRange& other) const noexcept {
        return !empty() && !other.empty() && (end_ == other.start_ || other.end_ == start_);
    }
    // The shared points, or nullopt when there are none (disjoint, merely touching, or either
    // range empty).
    [[nodiscard]] constexpr std::optional<HalfOpenRange> intersection(
        const HalfOpenRange& other) const noexcept {
        const Point low = std::max(start_, other.start_);
        const Point high = std::min(end_, other.end_);
        if (low < high) {
            return HalfOpenRange{low, high};
        }
        return std::nullopt;
    }

    friend constexpr bool operator==(const HalfOpenRange&, const HalfOpenRange&) noexcept = default;
    // By start, then by end.
    friend constexpr std::strong_ordering operator<=>(const HalfOpenRange&,
                                                      const HalfOpenRange&) noexcept = default;

private:
    constexpr HalfOpenRange(Point start, Point end) noexcept : start_(start), end_(end) {}

    Point start_;
    Point end_;
};

// Minutes within ONE day, [start, end) with 0 <= start <= end <= 1440. 09:00 to 17:30 is
// [540, 1050). It never crosses midnight: a night shift is two intervals on two days.
using Interval = HalfOpenRange<Minute>;

// Whole days, [start, end) over day indices >= 0. Days 5, 6 and 7 are [5, 8); the single day d is
// [d, d + 1).
using DayRange = HalfOpenRange<DayIdx>;

// A time span on one day: a day index plus a minute Interval within that day. Always valid.
// Not the schedule's `Slot` (schedule.hpp), which is a scene placed on a day; a TimeSlot says only
// WHEN, and carries no scene.
class TimeSlot {
public:
    // InvalidArgument when `day` is not a valid day index (negative or default-constructed).
    [[nodiscard]] static Result<TimeSlot> create(DayIdx day, Interval span) noexcept;

    [[nodiscard]] constexpr DayIdx day() const noexcept { return day_; }
    [[nodiscard]] constexpr Interval span() const noexcept { return span_; }
    [[nodiscard]] constexpr Minute start() const noexcept { return span_.start(); }
    [[nodiscard]] constexpr Minute end() const noexcept { return span_.end(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return span_.empty(); }
    [[nodiscard]] constexpr std::int32_t length() const noexcept { return span_.length(); }

    // The slot is on `on_day` and its span contains `minute` (half-open).
    [[nodiscard]] constexpr bool contains(DayIdx on_day, Minute minute) const noexcept {
        return day_ == on_day && span_.contains(minute);
    }
    // Same day and the spans share at least one minute. Slots on different days never overlap.
    [[nodiscard]] constexpr bool overlaps(const TimeSlot& other) const noexcept {
        return day_ == other.day_ && span_.overlaps(other.span_);
    }

    friend constexpr bool operator==(const TimeSlot&, const TimeSlot&) noexcept = default;
    // By day, then by span.
    friend constexpr std::strong_ordering operator<=>(const TimeSlot&,
                                                      const TimeSlot&) noexcept = default;

private:
    constexpr TimeSlot(DayIdx day, Interval span) noexcept : day_(day), span_(span) {}

    DayIdx day_;
    Interval span_;
};

// ---- Helpers over sets of ranges and over raw integers at the boundary -----------------------

// The interval [start, end) from two raw minute counts, for data that arrives as integers (a
// schedule slot, a JSON file). `what` names the interval; every message starts with it, e.g.
// "slot time window". InvalidArgument when
//   - a time is outside 0..1440,
//   - end is before start (an interval cannot cross midnight), or
//   - the interval is empty and `allow_empty` is false.
[[nodiscard]] Result<Interval> make_interval(std::int32_t start, std::int32_t end,
                                             const std::string& what, bool allow_empty) noexcept;

// OK unless `interval` is empty; then InvalidArgument "<what>: end time equals start time; the
// window is empty". For the models that need a non-empty interval (working hours, a time lock).
[[nodiscard]] Status check_not_empty(const Interval& interval, const std::string& what) noexcept;

// The canonical form of a set of ranges: empty ranges dropped, sorted by start, overlapping or
// touching ranges merged ({1,3} and {3,5} become {1,5}). Total: a HalfOpenRange is always valid.
[[nodiscard]] std::vector<DayRange> normalize_day_ranges(std::vector<DayRange> ranges) noexcept;
[[nodiscard]] std::vector<Interval> normalize_intervals(std::vector<Interval> intervals) noexcept;

// True when `day` lies in one of `normalized` (the output of normalize_day_ranges: sorted, merged,
// non-overlapping). Binary search. An invalid day is in no range.
[[nodiscard]] bool contains_day(const std::vector<DayRange>& normalized, DayIdx day) noexcept;

}  // namespace cuecut::engine
