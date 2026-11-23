#include "cuecut/engine/day_interval.hpp"

#include <algorithm>
#include <string>

namespace cuecut::engine {

Result<std::vector<DayInterval>> normalize_day_intervals(
    const std::vector<DayInterval>& intervals) noexcept {
    std::vector<DayInterval> non_empty;
    non_empty.reserve(intervals.size());
    for (const DayInterval& interval : intervals) {
        if (!interval.valid()) {
            return Status::error(StatusCode::InvalidArgument,
                                 "day range must satisfy 0 <= start <= end",
                                 "start=" + std::to_string(interval.start.value()) +
                                     ", end=" + std::to_string(interval.end.value()));
        }
        if (!interval.empty()) {
            non_empty.push_back(interval);
        }
    }

    std::sort(non_empty.begin(), non_empty.end(),
              [](const DayInterval& a, const DayInterval& b) { return a.start < b.start; });

    std::vector<DayInterval> merged;
    merged.reserve(non_empty.size());
    for (const DayInterval& interval : non_empty) {
        if (!merged.empty() && interval.start <= merged.back().end) {
            merged.back().end = std::max(merged.back().end, interval.end);
        } else {
            merged.push_back(interval);
        }
    }
    return merged;
}

}  // namespace cuecut::engine
