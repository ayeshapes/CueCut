#include "cuecut/engine/day_interval.hpp"

#include <gtest/gtest.h>

#include <vector>

using cuecut::engine::DayIdx;
using cuecut::engine::DayInterval;
using cuecut::engine::normalize_day_intervals;
using cuecut::engine::StatusCode;

namespace {

DayInterval days(int start, int end) { return DayInterval{DayIdx{start}, DayIdx{end}}; }

}  // namespace

TEST(DayInterval, ContainsItsFirstDayButNotItsEnd) {
    const DayInterval range = days(5, 8);
    EXPECT_FALSE(range.contains(DayIdx{4}));
    EXPECT_TRUE(range.contains(DayIdx{5}));
    EXPECT_TRUE(range.contains(DayIdx{7}));
    EXPECT_FALSE(range.contains(DayIdx{8}));
}

TEST(DayInterval, EmptyRangeContainsNothing) {
    const DayInterval range = days(5, 5);
    EXPECT_TRUE(range.empty());
    EXPECT_TRUE(range.valid());
    EXPECT_FALSE(range.contains(DayIdx{5}));
}

TEST(DayInterval, IsInvalidWhenReversedOrNegative) {
    EXPECT_FALSE(days(8, 5).valid());
    EXPECT_FALSE(days(-1, 3).valid());
    EXPECT_FALSE(DayInterval{}.valid());
    EXPECT_TRUE(days(0, 1).valid());
}

TEST(NormalizeDayIntervals, SortsByStart) {
    const auto result = normalize_day_intervals({days(10, 12), days(1, 3), days(5, 7)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 3), days(5, 7), days(10, 12)}));
}

TEST(NormalizeDayIntervals, MergesOverlappingRanges) {
    const auto result = normalize_day_intervals({days(1, 5), days(3, 8), days(7, 10)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 10)}));
}

TEST(NormalizeDayIntervals, MergesTouchingRanges) {
    const auto result = normalize_day_intervals({days(3, 5), days(1, 3)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 5)}));
}

TEST(NormalizeDayIntervals, KeepsRangesSeparatedByAGapOfOneDay) {
    const auto result = normalize_day_intervals({days(1, 3), days(4, 6)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 3), days(4, 6)}));
}

TEST(NormalizeDayIntervals, AbsorbsANestedRange) {
    const auto result = normalize_day_intervals({days(1, 10), days(3, 4)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 10)}));
}

TEST(NormalizeDayIntervals, CollapsesDuplicates) {
    const auto result = normalize_day_intervals({days(2, 4), days(2, 4), days(2, 4)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(2, 4)}));
}

TEST(NormalizeDayIntervals, DropsEmptyRanges) {
    const auto result = normalize_day_intervals({days(5, 5), days(1, 2), days(9, 9)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<DayInterval>{days(1, 2)}));
}

TEST(NormalizeDayIntervals, ReturnsNothingForNothing) {
    const auto result = normalize_day_intervals({});
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().empty());
}

TEST(NormalizeDayIntervals, RejectsAReversedRange) {
    const auto result = normalize_day_intervals({days(1, 3), days(9, 4)});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "start=9, end=4");
}

TEST(NormalizeDayIntervals, RejectsANegativeStart) {
    EXPECT_EQ(normalize_day_intervals({days(-2, 3)}).status().code(), StatusCode::InvalidArgument);
}

TEST(ContainsDay, FindsDaysInsideRangesAndNotTheirEnds) {
    const std::vector<DayInterval> ranges{days(1, 4), days(6, 7), days(10, 20)};
    EXPECT_FALSE(cuecut::engine::contains_day(ranges, DayIdx{0}));
    EXPECT_TRUE(cuecut::engine::contains_day(ranges, DayIdx{1}));
    EXPECT_TRUE(cuecut::engine::contains_day(ranges, DayIdx{3}));
    EXPECT_FALSE(cuecut::engine::contains_day(ranges, DayIdx{4}));
    EXPECT_TRUE(cuecut::engine::contains_day(ranges, DayIdx{6}));
    EXPECT_FALSE(cuecut::engine::contains_day(ranges, DayIdx{7}));
    EXPECT_TRUE(cuecut::engine::contains_day(ranges, DayIdx{19}));
    EXPECT_FALSE(cuecut::engine::contains_day(ranges, DayIdx{20}));
}

TEST(ContainsDay, IsFalseForNoRangesAndForAnInvalidDay) {
    EXPECT_FALSE(cuecut::engine::contains_day({}, DayIdx{0}));
    EXPECT_FALSE(cuecut::engine::contains_day({days(0, 10)}, DayIdx{}));
    EXPECT_FALSE(cuecut::engine::contains_day({days(0, 10)}, DayIdx{-1}));
}
