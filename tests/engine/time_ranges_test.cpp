// Helpers over sets of DayRange / Interval and over raw minute counts (time_model.hpp). These are
// the tests of the former day_interval.hpp and minute_window.hpp stand-ins, moved over with the
// code (ticket: remove the stand-ins); the type-level tests live in time_model_test.cpp.
#include <gtest/gtest.h>

#include <vector>

#include "cuecut/engine/time_model.hpp"

using cuecut::engine::check_not_empty;
using cuecut::engine::contains_day;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Interval;
using cuecut::engine::make_interval;
using cuecut::engine::Minute;
using cuecut::engine::normalize_day_ranges;
using cuecut::engine::normalize_intervals;
using cuecut::engine::StatusCode;

namespace {

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }
Interval window(int start, int end) { return Interval::create(Minute{start}, Minute{end}).value(); }

}  // namespace

TEST(NormalizeDayRanges, SortsByStart) {
    EXPECT_EQ(normalize_day_ranges({days(10, 12), days(1, 3), days(5, 7)}),
              (std::vector<DayRange>{days(1, 3), days(5, 7), days(10, 12)}));
}

TEST(NormalizeDayRanges, MergesOverlappingRanges) {
    EXPECT_EQ(normalize_day_ranges({days(1, 5), days(3, 8), days(7, 10)}),
              (std::vector<DayRange>{days(1, 10)}));
}

TEST(NormalizeDayRanges, MergesTouchingRanges) {
    EXPECT_EQ(normalize_day_ranges({days(3, 5), days(1, 3)}), (std::vector<DayRange>{days(1, 5)}));
}

TEST(NormalizeDayRanges, KeepsRangesSeparatedByAGapOfOneDay) {
    EXPECT_EQ(normalize_day_ranges({days(1, 3), days(4, 6)}),
              (std::vector<DayRange>{days(1, 3), days(4, 6)}));
}

TEST(NormalizeDayRanges, AbsorbsANestedRange) {
    EXPECT_EQ(normalize_day_ranges({days(1, 10), days(3, 4)}),
              (std::vector<DayRange>{days(1, 10)}));
}

TEST(NormalizeDayRanges, CollapsesDuplicates) {
    EXPECT_EQ(normalize_day_ranges({days(2, 4), days(2, 4), days(2, 4)}),
              (std::vector<DayRange>{days(2, 4)}));
}

TEST(NormalizeDayRanges, DropsEmptyRanges) {
    EXPECT_EQ(normalize_day_ranges({days(5, 5), days(1, 2), days(9, 9)}),
              (std::vector<DayRange>{days(1, 2)}));
}

TEST(NormalizeDayRanges, ReturnsNothingForNothing) {
    EXPECT_TRUE(normalize_day_ranges({}).empty());
}

// The two "rejects" tests of normalize_day_intervals: a reversed or negative range can no longer
// reach a normalizer, because DayRange::create refuses to build it, with the same message.
TEST(DayRangeCreate, RejectsAReversedRangeWithTheOldMessage) {
    const auto result = DayRange::create(DayIdx{9}, DayIdx{4});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "day range must satisfy 0 <= start <= end");
    EXPECT_EQ(result.status().context().value_or(""), "start=9, end=4");
}

TEST(DayRangeCreate, RejectsANegativeStart) {
    EXPECT_EQ(DayRange::create(DayIdx{-2}, DayIdx{3}).status().code(), StatusCode::InvalidArgument);
}

TEST(ContainsDay, FindsDaysInsideRangesAndNotTheirEnds) {
    const std::vector<DayRange> ranges{days(1, 4), days(6, 7), days(10, 20)};
    EXPECT_FALSE(contains_day(ranges, DayIdx{0}));
    EXPECT_TRUE(contains_day(ranges, DayIdx{1}));
    EXPECT_TRUE(contains_day(ranges, DayIdx{3}));
    EXPECT_FALSE(contains_day(ranges, DayIdx{4}));
    EXPECT_TRUE(contains_day(ranges, DayIdx{6}));
    EXPECT_FALSE(contains_day(ranges, DayIdx{7}));
    EXPECT_TRUE(contains_day(ranges, DayIdx{19}));
    EXPECT_FALSE(contains_day(ranges, DayIdx{20}));
}

TEST(ContainsDay, IsFalseForNoRangesAndForAnInvalidDay) {
    EXPECT_FALSE(contains_day({}, DayIdx{0}));
    EXPECT_FALSE(contains_day({days(0, 10)}, DayIdx{}));
    EXPECT_FALSE(contains_day({days(0, 10)}, DayIdx{-1}));
}

TEST(MakeInterval, AcceptsAWindowInsideTheDay) {
    const auto result = make_interval(480, 1020, "working hours", false);
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), window(480, 1020));
}

TEST(MakeInterval, RejectsAWindowThatCrossesMidnightAndSaysSo) {
    const auto result = make_interval(1320, 120, "permit time window", true);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(),
              "permit time window: end time is before start time; a window cannot cross "
              "midnight (split it into one window per day)");
    EXPECT_EQ(result.status().context().value_or(""), "start=1320, end=120");
}

TEST(MakeInterval, RejectsTimesOutsideTheDay) {
    EXPECT_EQ(make_interval(-5, 60, "w", true).status().message(),
              "w: times must be between 0 and 1440 minutes");
    EXPECT_EQ(make_interval(60, 1500, "w", true).status().message(),
              "w: times must be between 0 and 1440 minutes");
}

TEST(MakeInterval, RejectsAnEmptyWindowOnlyWhenAskedTo) {
    EXPECT_TRUE(make_interval(600, 600, "w", true).ok());
    const auto result = make_interval(600, 600, "w", false);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(), "w: end time equals start time; the window is empty");
}

TEST(MakeInterval, ReachesMidnightAtTheEndOfTheDay) {
    EXPECT_EQ(make_interval(1320, 1440, "w", false).value(), window(1320, 1440));
}

TEST(CheckNotEmpty, AcceptsANonEmptyIntervalAndRejectsAnEmptyOne) {
    EXPECT_TRUE(check_not_empty(window(480, 481), "w").ok());
    const auto status = check_not_empty(window(600, 600), "w");
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(status.message(), "w: end time equals start time; the window is empty");
    EXPECT_EQ(status.context().value_or(""), "start=600, end=600");
}

TEST(NormalizeIntervals, SortsAndMergesOverlappingAndTouchingWindows) {
    EXPECT_EQ(normalize_intervals({window(720, 900), window(480, 600), window(600, 660),
                                   window(650, 700), window(800, 1000), window(1100, 1100)}),
              (std::vector<Interval>{window(480, 700), window(720, 1000)}));
}

TEST(NormalizeIntervals, ReturnsNothingForNothing) { EXPECT_TRUE(normalize_intervals({}).empty()); }
