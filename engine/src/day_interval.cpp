#include "cuecut/engine/day_interval.hpp"

#include <algorithm>
#include <string>

#include "cuecut/engine/range_merge.hpp"

namespace cuecut::engine {

Result<std::vector<DayInterval>> normalize_day_intervals(
    const std::vector<DayInterval>& intervals) noexcept {
    for (const DayInterval& interval : intervals) {
        if (!interval.valid()) {
            return Status::error(StatusCode::InvalidArgument,
                                 "day range must satisfy 0 <= start <= end",
                                 "start=" + std::to_string(interval.start.value()) +
                                     ", end=" + std::to_string(interval.end.value()));
        }
    }
    return detail::sort_and_merge(intervals);
}

bool contains_day(const std::vector<DayInterval>& normalized, DayIdx day) noexcept {
    if (!day.valid()) {
        return false;
    }
    // Ranges are sorted and disjoint, so their ends are sorted too: the only
    // candidate is the first range that ends after `day`.
    const auto range = std::lower_bound(
        normalized.begin(), normalized.end(), day,
        [](const DayInterval& interval, DayIdx target) { return interval.end <= target; });
    return range != normalized.end() && range->contains(day);
}

}  // namespace cuecut::engine
