#pragma once

#include <algorithm>
#include <utility>
#include <vector>

namespace cuecut::engine::detail {

// The one sort-and-merge step behind every "normalize a set of half-open
// ranges" function (day ranges, minute-of-day windows). It does no validation:
// callers reject invalid ranges first.
//
// `Range` needs `start` and `end` members that compare with `<` and `<=`, and an
// `empty()` member. Returns the canonical form: empty ranges dropped, sorted by
// start, overlapping or touching ranges merged ({1,3} and {3,5} become {1,5}).
template <typename Range>
[[nodiscard]] std::vector<Range> sort_and_merge(std::vector<Range> ranges) {
    ranges.erase(std::remove_if(ranges.begin(), ranges.end(),
                                [](const Range& range) { return range.empty(); }),
                 ranges.end());
    std::sort(ranges.begin(), ranges.end(),
              [](const Range& a, const Range& b) { return a.start < b.start; });

    std::vector<Range> merged;
    merged.reserve(ranges.size());
    for (const Range& range : ranges) {
        if (!merged.empty() && range.start <= merged.back().end) {
            merged.back().end = std::max(merged.back().end, range.end);
        } else {
            merged.push_back(range);
        }
    }
    return merged;
}

}  // namespace cuecut::engine::detail
