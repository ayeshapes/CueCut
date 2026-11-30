#include "cuecut/engine/time_model.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>

using cuecut::engine::add_days;
using cuecut::engine::add_minutes;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Interval;
using cuecut::engine::kMinutesPerDay;
using cuecut::engine::Minute;
using cuecut::engine::StatusCode;
using cuecut::engine::TimeSlot;

namespace {

constexpr std::int32_t kInt32Max = std::numeric_limits<std::int32_t>::max();
constexpr std::int32_t kInt32Min = std::numeric_limits<std::int32_t>::min();

// Fixtures are valid by construction, so .value() is safe here.
// The context text of a status, "" when it has none.
std::string context_of(const cuecut::engine::Status& status) {
    return status.context().value_or("");
}

Interval iv(std::int32_t start, std::int32_t end) {
    return Interval::create(Minute{start}, Minute{end}).value();
}
DayRange dr(std::int32_t start, std::int32_t end) {
    return DayRange::create(DayIdx{start}, DayIdx{end}).value();
}
TimeSlot slot(std::int32_t day, std::int32_t start, std::int32_t end) {
    return TimeSlot::create(DayIdx{day}, iv(start, end)).value();
}

// Compile-time checks: a Minute is not an int and not a day index.
static_assert(!std::is_convertible_v<std::int32_t, Minute>);
static_assert(!std::is_convertible_v<Minute, std::int32_t>);
static_assert(!std::is_constructible_v<Minute, DayIdx>);
static_assert(!std::is_constructible_v<DayIdx, Minute>);
static_assert(!std::is_same_v<Interval, DayRange>);
static_assert(!std::is_constructible_v<Interval, DayRange>);

}  // namespace

// ---------------------------------------------------------------------------------------------
// Minute

TEST(Minute, HoldsMinutesSinceMidnight) {
    EXPECT_EQ(Minute{540}.value(), 540);  // 09:00 = 9 * 60 = 540
}

TEST(Minute, IsValidFromMidnightToTheEndOfDayBoundary) {
    EXPECT_TRUE(Minute{0}.valid());                    // 00:00, the first minute
    EXPECT_TRUE(Minute{1439}.valid());                 // 23:59, the last minute of the day
    EXPECT_TRUE(Minute{kMinutesPerDay}.valid());       // 1440 = 24 * 60: midnight ending the day
    EXPECT_FALSE(Minute{-1}.valid());                  // before the day
    EXPECT_FALSE(Minute{kMinutesPerDay + 1}.valid());  // past the end-of-day boundary
}

TEST(Minute, DefaultConstructedIsInvalid) { EXPECT_FALSE(Minute{}.valid()); }

TEST(Minute, NamedConstantsAreMidnightAndEndOfDay) {
    EXPECT_EQ(Minute::midnight().value(), 0);
    EXPECT_EQ(Minute::end_of_day().value(), 1440);  // 24 * 60
}

TEST(Minute, ComparesByValue) {
    EXPECT_LT(Minute{539}, Minute{540});
    EXPECT_EQ(Minute{540}, Minute{540});
    EXPECT_GT(Minute{541}, Minute{540});
}

// ---------------------------------------------------------------------------------------------
// add_minutes

TEST(AddMinutes, MovesForwardAndBackward) {
    EXPECT_EQ(add_minutes(Minute{540}, 60).value(), Minute{600});  // 540 + 60 = 600 (10:00)
    EXPECT_EQ(add_minutes(Minute{540}, -540).value(), Minute{0});  // 540 - 540 = 0
    EXPECT_EQ(add_minutes(Minute{540}, 0).value(), Minute{540});   // unchanged
}

TEST(AddMinutes, AllowsLandingExactlyOnTheEndOfDayBoundary) {
    EXPECT_EQ(add_minutes(Minute{1380}, 60).value(), Minute{1440});  // 1380 + 60 = 1440
}

TEST(AddMinutes, RejectsLeavingTheDay) {
    EXPECT_EQ(add_minutes(Minute{1380}, 61).status().code(),
              StatusCode::InvalidArgument);  // 1380 + 61 = 1441 > 1440
    EXPECT_EQ(add_minutes(Minute{0}, -1).status().code(),
              StatusCode::InvalidArgument);  // 0 - 1 = -1 < 0
}

TEST(AddMinutes, RejectsInt32ExtremesWithoutWrapping) {
    // In 32-bit arithmetic 540 + INT32_MAX would wrap to a negative number; it must be an error.
    EXPECT_EQ(add_minutes(Minute{540}, kInt32Max).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(add_minutes(Minute{540}, kInt32Min).status().code(), StatusCode::InvalidArgument);
}

TEST(AddMinutes, RejectsAnInvalidStartMinute) {
    EXPECT_EQ(add_minutes(Minute{}, 0).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(add_minutes(Minute{1441}, -1).status().code(), StatusCode::InvalidArgument);
}

// ---------------------------------------------------------------------------------------------
// add_days

TEST(AddDays, MovesForwardAndBackward) {
    EXPECT_EQ(add_days(DayIdx{10}, 5).value(), DayIdx{15});   // 10 + 5
    EXPECT_EQ(add_days(DayIdx{10}, -10).value(), DayIdx{0});  // 10 - 10 = 0, the project start
    EXPECT_EQ(add_days(DayIdx{0}, 0).value(), DayIdx{0});
}

TEST(AddDays, RejectsGoingBeforeDayZero) {
    EXPECT_EQ(add_days(DayIdx{10}, -11).status().code(), StatusCode::InvalidArgument);  // -1
}

TEST(AddDays, AcceptsTheLargestDayIndexAndRejectsOneMore) {
    EXPECT_EQ(add_days(DayIdx{kInt32Max - 1}, 1).value(), DayIdx{kInt32Max});  // 2^31 - 1
    EXPECT_EQ(add_days(DayIdx{kInt32Max}, 0).value(), DayIdx{kInt32Max});
    EXPECT_EQ(add_days(DayIdx{kInt32Max}, 1).status().code(),
              StatusCode::InvalidArgument);  // 2^31 does not fit
    EXPECT_EQ(add_days(DayIdx{0}, kInt32Min).status().code(), StatusCode::InvalidArgument);
}

TEST(AddDays, RejectsAnInvalidStartDay) {
    EXPECT_EQ(add_days(DayIdx{}, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(add_days(DayIdx{-5}, 10).status().code(), StatusCode::InvalidArgument);
}

// ---------------------------------------------------------------------------------------------
// Interval: construction

TEST(Interval, HoldsAWorkingWindowWithItsLength) {
    const Interval window = iv(540, 1050);  // 09:00 to 17:30
    EXPECT_EQ(window.start(), Minute{540});
    EXPECT_EQ(window.end(), Minute{1050});
    EXPECT_EQ(window.length(), 510);  // 1050 - 540 = 510 minutes = 8 h 30 min
    EXPECT_FALSE(window.empty());
}

TEST(Interval, AcceptsTheWholeDay) {
    const Interval day = iv(0, 1440);
    EXPECT_EQ(day.length(), 1440);  // 1440 - 0
}

TEST(Interval, AcceptsEmptyIntervalsIncludingAtBothDayBoundaries) {
    for (const std::int32_t at : {0, 600, 1440}) {
        const Interval empty = iv(at, at);
        EXPECT_TRUE(empty.empty());
        EXPECT_EQ(empty.length(), 0);  // at - at
    }
}

TEST(Interval, RejectsAReversedInterval) {
    const auto result = Interval::create(Minute{600}, Minute{599});
    EXPECT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(Interval, RejectsMinutesOutsideTheDay) {
    EXPECT_EQ(Interval::create(Minute{-1}, Minute{10}).status().code(),
              StatusCode::InvalidArgument);  // start before midnight
    EXPECT_EQ(Interval::create(Minute{0}, Minute{1441}).status().code(),
              StatusCode::InvalidArgument);  // end past 1440
    EXPECT_EQ(Interval::create(Minute{1441}, Minute{1441}).status().code(),
              StatusCode::InvalidArgument);  // empty, but outside the day
    EXPECT_EQ(Interval::create(Minute{}, Minute{10}).status().code(),
              StatusCode::InvalidArgument);  // default-constructed (invalid) start
}

TEST(Interval, ErrorMessageNamesTheBoundsAndTheUnit) {
    const auto status = Interval::create(Minute{600}, Minute{599}).status();
    EXPECT_NE(status.message().find("minute"), std::string::npos);
    EXPECT_NE(context_of(status).find("start=600"), std::string::npos);
    EXPECT_NE(context_of(status).find("end=599"), std::string::npos);
}

TEST(Interval, OrdersByStartThenEnd) {
    EXPECT_LT(iv(10, 20), iv(11, 12));  // earlier start first
    EXPECT_LT(iv(10, 20), iv(10, 21));  // same start, earlier end first
    EXPECT_EQ(iv(10, 20), iv(10, 20));
}

// ---------------------------------------------------------------------------------------------
// Interval: contains a minute (half-open: the start is in, the end is out)

TEST(Interval, ContainsItsFirstMinuteButNotItsEnd) {
    const Interval window = iv(10, 20);  // minutes 10..19
    EXPECT_FALSE(window.contains(Minute{9}));
    EXPECT_TRUE(window.contains(Minute{10}));
    EXPECT_TRUE(window.contains(Minute{19}));
    EXPECT_FALSE(window.contains(Minute{20}));
}

TEST(Interval, EmptyIntervalContainsNoMinute) {
    const Interval empty = iv(10, 10);
    EXPECT_FALSE(empty.contains(Minute{9}));
    EXPECT_FALSE(empty.contains(Minute{10}));
    EXPECT_FALSE(empty.contains(Minute{11}));
}

TEST(Interval, WholeDayContainsEveryMinuteExceptTheEndOfDayBoundary) {
    const Interval day = iv(0, 1440);
    EXPECT_TRUE(day.contains(Minute{0}));
    EXPECT_TRUE(day.contains(Minute{1439}));
    EXPECT_FALSE(day.contains(Minute{1440}));  // 1440 is the next day's midnight
}

TEST(Interval, ContainsNoMinuteOutsideTheDay) {
    const Interval day = iv(0, 1440);
    EXPECT_FALSE(day.contains(Minute{-1}));
    EXPECT_FALSE(day.contains(Minute{1441}));
    EXPECT_FALSE(day.contains(Minute{}));
}

// ---------------------------------------------------------------------------------------------
// Interval: contains an interval

TEST(Interval, ContainsAnIntervalThatLiesInsideIt) {
    const Interval outer = iv(10, 20);
    EXPECT_TRUE(outer.contains(iv(10, 20)));  // itself
    EXPECT_TRUE(outer.contains(iv(12, 18)));  // strictly inside
    EXPECT_TRUE(outer.contains(iv(10, 15)));  // shares the start
    EXPECT_TRUE(outer.contains(iv(15, 20)));  // shares the end
    EXPECT_TRUE(outer.contains(iv(19, 20)));  // the last minute alone
}

TEST(Interval, DoesNotContainAnIntervalThatSticksOut) {
    const Interval outer = iv(10, 20);
    EXPECT_FALSE(outer.contains(iv(9, 15)));   // one minute early
    EXPECT_FALSE(outer.contains(iv(15, 21)));  // one minute late
    EXPECT_FALSE(outer.contains(iv(0, 100)));  // bigger
    EXPECT_FALSE(outer.contains(iv(20, 30)));  // touching, outside
    EXPECT_FALSE(outer.contains(iv(30, 40)));  // disjoint
}

TEST(Interval, EmptyIntervalContainsNoIntervalAndIsContainedByNone) {
    const Interval empty = iv(10, 10);
    EXPECT_FALSE(empty.contains(empty));  // an empty interval contains nothing
    EXPECT_FALSE(empty.contains(iv(10, 11)));
    EXPECT_FALSE(iv(0, 100).contains(empty));  // nothing is being placed, so nothing is contained
    EXPECT_FALSE(iv(0, 100).contains(iv(50, 50)));
}

// ---------------------------------------------------------------------------------------------
// Interval: overlaps

TEST(Interval, OverlapsWhenTheyShareAtLeastOneMinute) {
    const Interval base = iv(10, 20);
    EXPECT_TRUE(base.overlaps(iv(15, 25)));  // minutes 15..19 shared
    EXPECT_TRUE(base.overlaps(iv(19, 30)));  // minute 19 shared, the smallest overlap at the end
    EXPECT_TRUE(base.overlaps(iv(0, 11)));   // minute 10 shared, the smallest overlap at the start
    EXPECT_TRUE(base.overlaps(iv(10, 20)));  // identical
    EXPECT_TRUE(base.overlaps(iv(12, 18)));  // nested
    EXPECT_TRUE(base.overlaps(iv(0, 100)));  // enclosing
}

TEST(Interval, TouchingHalfOpenIntervalsDoNotOverlap) {
    const Interval base = iv(10, 20);
    EXPECT_FALSE(
        base.overlaps(iv(20, 30)));  // base ends at 20 and this starts at 20: no shared minute
    EXPECT_FALSE(base.overlaps(iv(0, 10)));   // this ends at 10 and base starts at 10
    EXPECT_FALSE(base.overlaps(iv(21, 30)));  // a one-minute gap
    EXPECT_FALSE(base.overlaps(iv(0, 9)));
}

TEST(Interval, OverlapIsSymmetric) {
    const Interval a = iv(10, 20);
    const Interval b = iv(19, 30);
    const Interval c = iv(20, 30);
    EXPECT_EQ(a.overlaps(b), b.overlaps(a));
    EXPECT_EQ(a.overlaps(c), c.overlaps(a));
}

TEST(Interval, EmptyIntervalOverlapsNothing) {
    const Interval empty = iv(15, 15);
    EXPECT_FALSE(empty.overlaps(iv(10, 20)));  // it sits inside, but has no minute
    EXPECT_FALSE(iv(10, 20).overlaps(empty));
    EXPECT_FALSE(empty.overlaps(empty));
    EXPECT_FALSE(iv(10, 10).overlaps(iv(10, 20)));  // empty at the start of the other
    EXPECT_FALSE(iv(20, 20).overlaps(iv(10, 20)));  // empty at the end of the other
}

// ---------------------------------------------------------------------------------------------
// Interval: adjacency

TEST(Interval, TouchingIntervalsAreAdjacentInEitherOrder) {
    EXPECT_TRUE(iv(10, 20).adjacent_to(iv(20, 30)));     // first ends where second starts
    EXPECT_TRUE(iv(20, 30).adjacent_to(iv(10, 20)));     // and the other way round
    EXPECT_TRUE(iv(0, 720).adjacent_to(iv(720, 1440)));  // two halves of a day
}

TEST(Interval, IntervalsWithAGapOrAnOverlapAreNotAdjacent) {
    EXPECT_FALSE(iv(10, 20).adjacent_to(iv(21, 30)));  // minute 20 lies between them
    EXPECT_FALSE(iv(10, 20).adjacent_to(iv(19, 30)));  // they overlap by minute 19
    EXPECT_FALSE(iv(10, 20).adjacent_to(iv(10, 20)));  // identical: overlapping, not touching
    EXPECT_FALSE(iv(10, 20).adjacent_to(iv(40, 50)));
}

TEST(Interval, EmptyIntervalIsAdjacentToNothing) {
    EXPECT_FALSE(iv(10, 20).adjacent_to(iv(20, 20)));  // empty interval at the end
    EXPECT_FALSE(iv(10, 10).adjacent_to(iv(10, 20)));  // empty interval at the start
    EXPECT_FALSE(iv(5, 5).adjacent_to(iv(5, 5)));
}

TEST(Interval, AdjacentIntervalsNeverOverlap) {
    const Interval a = iv(100, 200);
    const Interval b = iv(200, 300);
    EXPECT_TRUE(a.adjacent_to(b));
    EXPECT_FALSE(a.overlaps(b));
}

// ---------------------------------------------------------------------------------------------
// Interval: intersection

TEST(Interval, IntersectionIsTheSharedMinutes) {
    const auto shared = iv(10, 20).intersection(iv(15, 25));
    EXPECT_EQ(shared, iv(15, 20));  // starts at max(10, 15) = 15, ends at min(20, 25) = 20
    EXPECT_EQ(shared.has_value() ? shared.value().length() : -1, 5);  // 20 - 15
}

TEST(Interval, IntersectionCanBeASingleMinute) {
    const auto shared = iv(10, 20).intersection(iv(19, 30));
    EXPECT_EQ(shared, iv(19, 20));  // max(10, 19) = 19, min(20, 30) = 20
    EXPECT_EQ(shared.has_value() ? shared.value().length() : -1, 1);
}

TEST(Interval, IntersectionWithANestedIntervalIsTheNestedOne) {
    EXPECT_EQ(iv(10, 20).intersection(iv(12, 18)), iv(12, 18));
    EXPECT_EQ(iv(12, 18).intersection(iv(10, 20)), iv(12, 18));
}

TEST(Interval, IntersectionWithItselfIsItself) {
    EXPECT_EQ(iv(10, 20).intersection(iv(10, 20)), iv(10, 20));
}

TEST(Interval, IntersectionWithTheWholeDayIsTheOtherInterval) {
    EXPECT_EQ(iv(0, 1440).intersection(iv(540, 1050)), iv(540, 1050));
}

TEST(Interval, IntersectionIsSymmetric) {
    EXPECT_EQ(iv(10, 20).intersection(iv(15, 25)), iv(15, 25).intersection(iv(10, 20)));
}

TEST(Interval, IntersectionOfTouchingIntervalsIsNone) {
    EXPECT_EQ(iv(10, 20).intersection(iv(20, 30)), std::nullopt);  // no shared minute
    EXPECT_EQ(iv(10, 20).intersection(iv(0, 10)), std::nullopt);
}

TEST(Interval, IntersectionOfDisjointIntervalsIsNone) {
    EXPECT_EQ(iv(10, 20).intersection(iv(30, 40)), std::nullopt);
    EXPECT_EQ(iv(10, 20).intersection(iv(21, 30)), std::nullopt);
}

TEST(Interval, IntersectionWithAnEmptyIntervalIsNone) {
    EXPECT_EQ(iv(10, 20).intersection(iv(15, 15)), std::nullopt);
    EXPECT_EQ(iv(15, 15).intersection(iv(10, 20)), std::nullopt);
    EXPECT_EQ(iv(15, 15).intersection(iv(15, 15)), std::nullopt);
}

// ---------------------------------------------------------------------------------------------
// DayRange (the same half-open rules over day indices)

TEST(DayRange, HoldsDaysFiveToSeven) {
    const DayRange range = dr(5, 8);  // days 5, 6, 7
    EXPECT_EQ(range.start(), DayIdx{5});
    EXPECT_EQ(range.end(), DayIdx{8});
    EXPECT_EQ(range.length(), 3);  // 8 - 5
}

TEST(DayRange, SingleDayIsOneDayLong) {
    const DayRange range = dr(9, 10);
    EXPECT_EQ(range.length(), 1);  // 10 - 9
    EXPECT_TRUE(range.contains(DayIdx{9}));
    EXPECT_FALSE(range.contains(DayIdx{10}));
}

TEST(DayRange, ContainsItsFirstDayButNotItsEnd) {
    const DayRange range = dr(5, 8);
    EXPECT_FALSE(range.contains(DayIdx{4}));
    EXPECT_TRUE(range.contains(DayIdx{5}));
    EXPECT_TRUE(range.contains(DayIdx{7}));
    EXPECT_FALSE(range.contains(DayIdx{8}));
}

TEST(DayRange, EmptyRangeContainsNoDay) {
    const DayRange range = dr(5, 5);
    EXPECT_TRUE(range.empty());
    EXPECT_EQ(range.length(), 0);
    EXPECT_FALSE(range.contains(DayIdx{5}));
}

TEST(DayRange, ContainsNoInvalidDay) {
    EXPECT_FALSE(dr(0, 10).contains(DayIdx{-1}));
    EXPECT_FALSE(dr(0, 10).contains(DayIdx{}));
}

TEST(DayRange, StartsAtDayZero) {
    const DayRange range = dr(0, 1);
    EXPECT_TRUE(range.contains(DayIdx{0}));
    EXPECT_EQ(range.length(), 1);
}

TEST(DayRange, RejectsReversedOrNegativeBounds) {
    EXPECT_EQ(DayRange::create(DayIdx{8}, DayIdx{5}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(DayRange::create(DayIdx{-1}, DayIdx{3}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(DayRange::create(DayIdx{0}, DayIdx{}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(DayRange::create(DayIdx{}, DayIdx{}).status().code(), StatusCode::InvalidArgument);
}

TEST(DayRange, ErrorMessageNamesTheUnit) {
    const auto status = DayRange::create(DayIdx{8}, DayIdx{5}).status();
    EXPECT_NE(status.message().find("day"), std::string::npos);
    EXPECT_NE(context_of(status).find("start=8"), std::string::npos);
    EXPECT_NE(context_of(status).find("end=5"), std::string::npos);
}

TEST(DayRange, HoldsTheLargestDayIndex) {
    const DayRange range = dr(kInt32Max - 1, kInt32Max);  // the last representable day, alone
    EXPECT_EQ(range.length(), 1);                         // 2^31 - 1 - (2^31 - 2)
    EXPECT_TRUE(range.contains(DayIdx{kInt32Max - 1}));
    EXPECT_FALSE(range.contains(DayIdx{kInt32Max}));
    EXPECT_EQ(dr(0, kInt32Max).length(), kInt32Max);  // the longest range: no overflow
}

TEST(DayRange, ContainsRangesAndOverlapsLikeAnInterval) {
    const DayRange base = dr(5, 8);
    EXPECT_TRUE(base.contains(dr(6, 8)));
    EXPECT_FALSE(base.contains(dr(6, 9)));
    EXPECT_TRUE(base.overlaps(dr(7, 10)));   // day 7 shared
    EXPECT_FALSE(base.overlaps(dr(8, 10)));  // touching: day 8 is not in base
    EXPECT_TRUE(base.adjacent_to(dr(8, 10)));
    EXPECT_FALSE(base.adjacent_to(dr(9, 10)));  // day 8 lies between
}

TEST(DayRange, IntersectionIsTheSharedDays) {
    EXPECT_EQ(dr(5, 8).intersection(dr(7, 10)), dr(7, 8));  // max(5, 7) = 7, min(8, 10) = 8
    EXPECT_EQ(dr(5, 8).intersection(dr(8, 10)), std::nullopt);
    EXPECT_EQ(dr(5, 8).intersection(dr(6, 6)), std::nullopt);
}

TEST(DayRange, OrdersByStartThenEnd) {
    EXPECT_LT(dr(1, 9), dr(2, 3));
    EXPECT_LT(dr(1, 3), dr(1, 4));
}

// ---------------------------------------------------------------------------------------------
// TimeSlot: a minute interval on one day

TEST(TimeSlot, HoldsADayAndAMinuteInterval) {
    const TimeSlot s = slot(3, 540, 1050);  // day 3, 09:00 to 17:30
    EXPECT_EQ(s.day(), DayIdx{3});
    EXPECT_EQ(s.span(), iv(540, 1050));
    EXPECT_EQ(s.start(), Minute{540});
    EXPECT_EQ(s.end(), Minute{1050});
    EXPECT_EQ(s.length(), 510);  // 1050 - 540
    EXPECT_FALSE(s.empty());
}

TEST(TimeSlot, AcceptsDayZeroAndAnEmptySpan) {
    EXPECT_TRUE(slot(0, 0, 0).empty());
    EXPECT_EQ(slot(0, 0, 1440).length(), 1440);
}

TEST(TimeSlot, RejectsAnInvalidDay) {
    EXPECT_EQ(TimeSlot::create(DayIdx{-1}, iv(0, 10)).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(TimeSlot::create(DayIdx{}, iv(0, 10)).status().code(), StatusCode::InvalidArgument);
}

TEST(TimeSlot, ContainsAMinuteOnItsOwnDayOnly) {
    const TimeSlot s = slot(3, 540, 1050);
    EXPECT_TRUE(s.contains(DayIdx{3}, Minute{540}));
    EXPECT_TRUE(s.contains(DayIdx{3}, Minute{1049}));
    EXPECT_FALSE(s.contains(DayIdx{3}, Minute{1050}));  // half-open end
    EXPECT_FALSE(s.contains(DayIdx{3}, Minute{539}));
    EXPECT_FALSE(s.contains(DayIdx{2}, Minute{600}));  // right minute, wrong day
    EXPECT_FALSE(s.contains(DayIdx{4}, Minute{600}));
}

TEST(TimeSlot, OverlapsOnlyOnTheSameDay) {
    const TimeSlot s = slot(3, 540, 1050);
    EXPECT_TRUE(s.overlaps(slot(3, 1000, 1100)));   // minutes 1000..1049 shared
    EXPECT_FALSE(s.overlaps(slot(3, 1050, 1100)));  // touching at 1050
    EXPECT_FALSE(s.overlaps(slot(4, 540, 1050)));   // same minutes, next day
    EXPECT_FALSE(s.overlaps(slot(3, 600, 600)));    // empty
}

TEST(TimeSlot, OrdersByDayThenSpan) {
    EXPECT_LT(slot(2, 900, 1000), slot(3, 0, 10));    // earlier day wins even with a later span
    EXPECT_LT(slot(3, 100, 200), slot(3, 101, 102));  // same day: earlier start first
    EXPECT_EQ(slot(3, 100, 200), slot(3, 100, 200));
}
