#pragma once

#include <algorithm>
#include <utility>
#include <vector>

#include "cuecut/engine/time_model.hpp"

namespace cuecut::engine::detail {

// The one sort-and-merge step behind every "normalize a set of half-open ranges" function (day
// ranges, minute-of-day intervals). Ranges are valid by construction, so nothing is validated.
//
// Returns the canonical form: empty ranges dropped, sorted by start, overlapping or touching
// ranges merged ({1,3} and {3,5} become {1,5}).
template <typename Point>
[[nodiscard]] std::vector<HalfOpenRange<Point>> sort_and_merge(
    std::vector<HalfOpenRange<Point>> ranges) {
    using Range = HalfOpenRange<Point>;
    ranges.erase(std::remove_if(ranges.begin(), ranges.end(),
                                [](const Range& range) { return range.empty(); }),
                 ranges.end());
    std::sort(ranges.begin(), ranges.end(),
              [](const Range& a, const Range& b) { return a.start() < b.start(); });

    std::vector<Range> merged;
    merged.reserve(ranges.size());
    for (const Range& range : ranges) {
        if (!merged.empty() && range.start() <= merged.back().end()) {
            // Both bounds are valid and start <= end, so create() cannot fail.
            merged.back() =
                Range::create(merged.back().start(), std::max(merged.back().end(), range.end()))
                    .value();
        } else {
            merged.push_back(range);
        }
    }
    return merged;
}

}  // namespace cuecut::engine::detail
