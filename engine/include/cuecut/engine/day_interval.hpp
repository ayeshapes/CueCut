#pragma once

#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// TODO(M1-02): minimal stand-in for the time model's Interval type, with only
// what the Scene (M1-03) and Actor (M1-04) models need. M1-02 replaces it with
// the real Interval and its overlap/contains/intersection helpers.
//
// A range of whole days, half-open: [start, end). `end` is one past the last
// day, so {5, 8} is days 5, 6 and 7, and a single day d is {d, d + 1}.
// A set of dates is a list of such ranges.
struct DayInterval {
    DayIdx start;
    DayIdx end;

    // 0 <= start <= end.
    [[nodiscard]] constexpr bool valid() const noexcept { return start.valid() && start <= end; }
    [[nodiscard]] constexpr bool empty() const noexcept { return start == end; }
    [[nodiscard]] constexpr bool contains(DayIdx day) const noexcept {
        return start <= day && day < end;
    }

    friend constexpr bool operator==(const DayInterval&, const DayInterval&) noexcept = default;
};

// Returns the canonical form of a set of day ranges: empty ranges dropped,
// sorted by start, and overlapping or touching ranges merged ({1,3} and {3,5}
// become {1,5}). InvalidArgument if any range is not valid().
[[nodiscard]] Result<std::vector<DayInterval>> normalize_day_intervals(
    const std::vector<DayInterval>& intervals) noexcept;

// True when `day` lies in one of `normalized` (the output of
// normalize_day_intervals: sorted, merged, non-overlapping). Binary search.
// An invalid day is in no range.
[[nodiscard]] bool contains_day(const std::vector<DayInterval>& normalized, DayIdx day) noexcept;

}  // namespace cuecut::engine
