#include "cuecut/engine/civil_date.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <string>

using cuecut::engine::CivilDate;
using cuecut::engine::DayIdx;
using cuecut::engine::days_in_month;
using cuecut::engine::is_leap_year;
using cuecut::engine::StatusCode;
using cuecut::engine::to_date;
using cuecut::engine::to_day_idx;

namespace {

// Fixtures are valid by construction, so .value() is safe here.
// The context text of a status, "" when it has none.
std::string context_of(const cuecut::engine::Status& status) {
    return status.context().value_or("");
}

CivilDate date(std::int32_t year, std::int32_t month, std::int32_t day) {
    return CivilDate::create(year, month, day).value();
}

// Day index of `d` when the production starts on `start`; the answer is hand-computed in each test.
std::int32_t idx(const CivilDate& start, const CivilDate& d) {
    return to_day_idx(start, d).value().value();
}

// The date `day` days after `start`.
CivilDate at(const CivilDate& start, std::int32_t day) {
    return to_date(start, DayIdx{day}).value();
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// Leap years: divisible by 4, except centuries, except multiples of 400

TEST(LeapYear, DivisibleByFourIsLeap) {
    EXPECT_TRUE(is_leap_year(2024));
    EXPECT_TRUE(is_leap_year(2028));  // 2028 = 4 * 507
    EXPECT_TRUE(is_leap_year(1996));  // 1996 = 4 * 499
}

TEST(LeapYear, NotDivisibleByFourIsNotLeap) {
    EXPECT_FALSE(is_leap_year(2027));
    EXPECT_FALSE(is_leap_year(2026));
    EXPECT_FALSE(is_leap_year(2029));
    EXPECT_FALSE(is_leap_year(1999));
}

TEST(LeapYear, CenturiesAreNotLeapUnlessDivisibleByFourHundred) {
    EXPECT_FALSE(is_leap_year(1700));  // 1700 = 100 * 17, 17 is not a multiple of 4
    EXPECT_FALSE(is_leap_year(1800));  // 100 * 18
    EXPECT_FALSE(is_leap_year(1900));  // 100 * 19
    EXPECT_FALSE(is_leap_year(2100));  // 100 * 21
    EXPECT_FALSE(is_leap_year(2200));  // 100 * 22
    EXPECT_TRUE(is_leap_year(1600));   // 400 * 4
    EXPECT_TRUE(is_leap_year(2000));   // 400 * 5
    EXPECT_TRUE(is_leap_year(2400));   // 400 * 6
}

TEST(LeapYear, IsDefinedAtTheEdgesOfTheSupportedRange) {
    EXPECT_FALSE(is_leap_year(1));     // 1 is not divisible by 4
    EXPECT_FALSE(is_leap_year(9999));  // odd
    EXPECT_TRUE(is_leap_year(4));
}

// ---------------------------------------------------------------------------------------------
// Days in a month

TEST(DaysInMonth, ListsAllTwelveMonthsOfAnOrdinaryYear) {
    // Jan 31, Feb 28, Mar 31, Apr 30, May 31, Jun 30, Jul 31, Aug 31, Sep 30, Oct 31, Nov 30, Dec
    // 31
    constexpr std::array<std::int32_t, 12> expected{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (std::int32_t month = 1; month <= 12; ++month) {
        EXPECT_EQ(days_in_month(2027, month).value(), expected[static_cast<std::size_t>(month - 1)])
            << "month " << month;
    }
}

TEST(DaysInMonth, FebruaryHasTwentyNineDaysInALeapYear) {
    EXPECT_EQ(days_in_month(2028, 2).value(), 29);
    EXPECT_EQ(days_in_month(2000, 2).value(), 29);  // divisible by 400
    EXPECT_EQ(days_in_month(1900, 2).value(), 28);  // century, not divisible by 400
    EXPECT_EQ(days_in_month(2100, 2).value(), 28);
    EXPECT_EQ(days_in_month(2400, 2).value(), 29);
}

TEST(DaysInMonth, OtherMonthsDoNotChangeInALeapYear) {
    EXPECT_EQ(days_in_month(2028, 1).value(), 31);
    EXPECT_EQ(days_in_month(2028, 3).value(), 31);
    EXPECT_EQ(days_in_month(2028, 4).value(), 30);
}

TEST(DaysInMonth, RejectsAMonthOutsideOneToTwelve) {
    EXPECT_EQ(days_in_month(2028, 0).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(days_in_month(2028, 13).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(days_in_month(2028, -1).status().code(), StatusCode::InvalidArgument);
}

// ---------------------------------------------------------------------------------------------
// CivilDate construction

TEST(CivilDate, HoldsAValidDate) {
    const CivilDate d = date(2028, 2, 29);
    EXPECT_EQ(d.year(), 2028);
    EXPECT_EQ(d.month(), 2);
    EXPECT_EQ(d.day(), 29);
}

TEST(CivilDate, AcceptsTheFirstAndLastSupportedDates) {
    EXPECT_TRUE(CivilDate::create(1, 1, 1).ok());
    EXPECT_TRUE(CivilDate::create(9999, 12, 31).ok());
}

TEST(CivilDate, AcceptsTheLastDayOfEveryMonthOfALeapYear) {
    constexpr std::array<std::int32_t, 12> last{31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (std::int32_t month = 1; month <= 12; ++month) {
        const std::int32_t day = last[static_cast<std::size_t>(month - 1)];
        EXPECT_TRUE(CivilDate::create(2028, month, day).ok()) << month << "/" << day;
        EXPECT_FALSE(CivilDate::create(2028, month, day + 1).ok()) << month << "/" << day + 1;
    }
}

TEST(CivilDate, RejectsTwentyNinthOfFebruaryInANonLeapYear) {
    EXPECT_EQ(CivilDate::create(2027, 2, 29).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(1900, 2, 29).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2100, 2, 29).status().code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(CivilDate::create(2000, 2, 29).ok());
    EXPECT_TRUE(CivilDate::create(2400, 2, 29).ok());
}

TEST(CivilDate, RejectsThirtyFirstOfA30DayMonth) {
    EXPECT_EQ(CivilDate::create(2028, 4, 31).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 6, 31).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 9, 31).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 11, 31).status().code(), StatusCode::InvalidArgument);
}

TEST(CivilDate, RejectsFieldsOutOfRange) {
    EXPECT_EQ(CivilDate::create(2028, 0, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 13, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 1, 0).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(2028, 1, 32).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(0, 1, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(-1, 1, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(10000, 1, 1).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(std::numeric_limits<std::int32_t>::max(), 1, 1).status().code(),
              StatusCode::InvalidArgument);
    EXPECT_EQ(CivilDate::create(std::numeric_limits<std::int32_t>::min(), 1, 1).status().code(),
              StatusCode::InvalidArgument);
}

TEST(CivilDate, ErrorContextShowsTheRejectedFields) {
    const auto status = CivilDate::create(2027, 2, 29).status();
    EXPECT_NE(context_of(status).find("year=2027"), std::string::npos);
    EXPECT_NE(context_of(status).find("month=2"), std::string::npos);
    EXPECT_NE(context_of(status).find("day=29"), std::string::npos);
}

TEST(CivilDate, OrdersChronologically) {
    EXPECT_LT(date(2027, 12, 31), date(2028, 1, 1));
    EXPECT_LT(date(2028, 1, 31), date(2028, 2, 1));
    EXPECT_LT(date(2028, 2, 28), date(2028, 2, 29));
    EXPECT_EQ(date(2028, 2, 29), date(2028, 2, 29));
}

// ---------------------------------------------------------------------------------------------
// Date to day index: month ends in a leap year, start 2028-01-01
//
// Offset of the first of each month from 1 January, leap year 2028 (month lengths
// 31 29 31 30 31 30 31 31 30 31 30 31):
//   Jan 0, Feb 31, Mar 31+29=60, Apr 60+31=91, May 91+30=121, Jun 121+31=152,
//   Jul 152+30=182, Aug 182+31=213, Sep 213+31=244, Oct 244+30=274, Nov 274+31=305,
//   Dec 305+30=335, and the next 1 January is 335+31=366.
// The last day of a month is the first of the next month minus 1.

TEST(ToDayIdx, StartDateIsDayZero) {
    EXPECT_EQ(idx(date(2028, 1, 1), date(2028, 1, 1)), 0);
    EXPECT_EQ(idx(date(2027, 12, 31), date(2027, 12, 31)), 0);
}

TEST(ToDayIdx, MonthEndsAndMonthStartsInALeapYear) {
    const CivilDate start = date(2028, 1, 1);
    struct Case {
        std::int32_t month;
        std::int32_t last_day;
        std::int32_t first_idx;  // 1st of the month
        std::int32_t last_idx;   // last day of the month = next first - 1
    };
    constexpr std::array<Case, 12> cases{{
        {1, 31, 0, 30},      // Jan: 31 - 1 = 30
        {2, 29, 31, 59},     // Feb: 60 - 1 = 59
        {3, 31, 60, 90},     // Mar: 91 - 1 = 90
        {4, 30, 91, 120},    // Apr: 121 - 1 = 120
        {5, 31, 121, 151},   // May: 152 - 1 = 151
        {6, 30, 152, 181},   // Jun: 182 - 1 = 181
        {7, 31, 182, 212},   // Jul: 213 - 1 = 212
        {8, 31, 213, 243},   // Aug: 244 - 1 = 243
        {9, 30, 244, 273},   // Sep: 274 - 1 = 273
        {10, 31, 274, 304},  // Oct: 305 - 1 = 304
        {11, 30, 305, 334},  // Nov: 335 - 1 = 334
        {12, 31, 335, 365},  // Dec: 366 - 1 = 365
    }};
    for (const Case& c : cases) {
        EXPECT_EQ(idx(start, date(2028, c.month, 1)), c.first_idx) << "first of month " << c.month;
        EXPECT_EQ(idx(start, date(2028, c.month, c.last_day)), c.last_idx)
            << "last of month " << c.month;
    }
}

TEST(ToDayIdx, MonthEndsAndMonthStartsInAnOrdinaryYear) {
    // 2027 month lengths 31 28 31 30 31 30 31 31 30 31 30 31, start 2027-01-01:
    // first of month  Jan 0, Feb 31, Mar 59, Apr 90, May 120, Jun 151, Jul 181, Aug 212,
    //                 Sep 243, Oct 273, Nov 304, Dec 334; last day = next first - 1;
    // 2028-01-01 = 334 + 31 = 365.
    const CivilDate start = date(2027, 1, 1);
    EXPECT_EQ(idx(start, date(2027, 1, 31)), 30);    // 31 - 1
    EXPECT_EQ(idx(start, date(2027, 2, 28)), 58);    // 59 - 1
    EXPECT_EQ(idx(start, date(2027, 3, 1)), 59);     // 31 + 28
    EXPECT_EQ(idx(start, date(2027, 3, 31)), 89);    // 90 - 1
    EXPECT_EQ(idx(start, date(2027, 4, 30)), 119);   // 120 - 1
    EXPECT_EQ(idx(start, date(2027, 6, 30)), 180);   // 181 - 1
    EXPECT_EQ(idx(start, date(2027, 9, 30)), 272);   // 273 - 1
    EXPECT_EQ(idx(start, date(2027, 11, 30)), 333);  // 334 - 1
    EXPECT_EQ(idx(start, date(2027, 12, 31)), 364);  // 365 - 1
    EXPECT_EQ(idx(start, date(2028, 1, 1)), 365);    // 365 days in 2027
}

TEST(ToDayIdx, TwentyEighthAndTwentyNinthOfFebruary2028) {
    const CivilDate start = date(2028, 1, 1);
    EXPECT_EQ(idx(start, date(2028, 2, 28)), 58);  // 31 (January) + 27 = 58
    EXPECT_EQ(idx(start, date(2028, 2, 29)), 59);  // the day after the 28th: 58 + 1
    EXPECT_EQ(idx(start, date(2028, 3, 1)), 60);   // 29 February exists, so 1 March is 59 + 1
}

TEST(ToDayIdx, TwentyEighthOfFebruaryThenFirstOfMarchIn2027HasNoLeapDay) {
    const CivilDate start = date(2027, 2, 28);
    EXPECT_EQ(idx(start, date(2027, 3, 1)), 1);  // 28 February is followed directly by 1 March
}

TEST(ToDayIdx, ThirtyFirstOfDecemberToFirstOfJanuary) {
    const CivilDate start = date(2027, 12, 31);
    EXPECT_EQ(idx(start, date(2028, 1, 1)), 1);      // the next calendar day
    EXPECT_EQ(idx(start, date(2028, 1, 31)), 31);    // 1 + 30
    EXPECT_EQ(idx(start, date(2028, 2, 29)), 60);    // 1 (Jan 1) + 59 (offset of 29 Feb from 1 Jan)
    EXPECT_EQ(idx(start, date(2028, 12, 31)), 366);  // 1 + 365 (offset of 31 Dec from 1 Jan 2028)
}

TEST(ToDayIdx, AStartInTheMiddleOfAMonthCountsAcrossTheMonthEnd) {
    const CivilDate start = date(2028, 2, 20);
    EXPECT_EQ(idx(start, date(2028, 2, 29)), 9);   // 29 - 20
    EXPECT_EQ(idx(start, date(2028, 3, 1)), 10);   // 9 + 1
    EXPECT_EQ(idx(start, date(2028, 3, 20)), 29);  // 10 + 19: 29 days in February since the 20th
}

TEST(ToDayIdx, AnchorsToTheUnixEpoch) {
    // 1970-01-01 to 2000-01-01: 30 years of 365 days = 10950, plus leap days
    // 1972, 76, 80, 84, 88, 92, 96 = 7, so 10957.
    const CivilDate epoch = date(1970, 1, 1);
    EXPECT_EQ(idx(epoch, date(2000, 1, 1)), 10957);
    EXPECT_EQ(idx(epoch, date(2000, 3, 1)), 11017);  // 10957 + 31 (Jan) + 29 (Feb 2000)
}

// ---------------------------------------------------------------------------------------------
// The 100-year and 400-year leap rules, seen from the day count

TEST(ToDayIdx, Year1900HasNoLeapDay) {
    const CivilDate start = date(1900, 2, 28);
    EXPECT_EQ(idx(start, date(1900, 3, 1)), 1);  // 1900 is a century not divisible by 400
}

TEST(ToDayIdx, Year2000HasALeapDay) {
    const CivilDate start = date(2000, 2, 28);
    EXPECT_EQ(idx(start, date(2000, 2, 29)), 1);  // divisible by 400
    EXPECT_EQ(idx(start, date(2000, 3, 1)), 2);
}

TEST(ToDayIdx, Year2100HasNoLeapDay) {
    const CivilDate start = date(2100, 2, 28);
    EXPECT_EQ(idx(start, date(2100, 3, 1)), 1);
}

TEST(ToDayIdx, Years1600And2400HaveALeapDay) {
    EXPECT_EQ(idx(date(1600, 2, 28), date(1600, 3, 1)), 2);  // 28 Feb, 29 Feb, 1 Mar
    EXPECT_EQ(idx(date(2400, 2, 28), date(2400, 3, 1)), 2);
    EXPECT_EQ(idx(date(1700, 2, 28), date(1700, 3, 1)), 1);  // 1700 is not leap
}

TEST(ToDayIdx, OneHundredYearsWithACenturyThatIsNotLeap) {
    // 1900-01-01 to 2000-01-01: 100 * 365 = 36500, plus leap days in 1900..1999:
    // 1904, 1908, ..., 1996 = (1996 - 1904) / 4 + 1 = 24; 1900 is not leap. 36500 + 24 = 36524.
    EXPECT_EQ(idx(date(1900, 1, 1), date(2000, 1, 1)), 36524);
}

TEST(ToDayIdx, OneHundredYearsWithACenturyThatIsLeap) {
    // 2000-01-01 to 2100-01-01: 36500 plus leap days in 2000..2099:
    // 2000, 2004, ..., 2096 = (2096 - 2000) / 4 + 1 = 25. 36500 + 25 = 36525.
    EXPECT_EQ(idx(date(2000, 1, 1), date(2100, 1, 1)), 36525);
}

TEST(ToDayIdx, OneHundredYearsStartingInANonLeapCentury) {
    // 2100-01-01 to 2200-01-01: 36500 plus leap days 2104, ..., 2196 = 24 (2100 and 2200 are
    // not leap). 36500 + 24 = 36524.
    EXPECT_EQ(idx(date(2100, 1, 1), date(2200, 1, 1)), 36524);
}

TEST(ToDayIdx, FourHundredYearsAreExactly146097Days) {
    // 400 * 365 = 146000, plus 100 multiples of four, minus 3 centuries that are not multiples
    // of 400 = 97 leap days. 146000 + 97 = 146097.
    EXPECT_EQ(idx(date(1600, 1, 1), date(2000, 1, 1)), 146097);
    EXPECT_EQ(idx(date(2000, 1, 1), date(2400, 1, 1)), 146097);
    EXPECT_EQ(idx(date(2001, 6, 15), date(2401, 6, 15)), 146097);  // any start: the cycle repeats
}

// ---------------------------------------------------------------------------------------------
// Date to day index: invalid input and the range limits

TEST(ToDayIdx, RejectsADateBeforeTheStart) {
    const CivilDate start = date(2028, 1, 1);
    EXPECT_EQ(to_day_idx(start, date(2027, 12, 31)).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(to_day_idx(start, date(2000, 1, 1)).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(to_day_idx(date(2028, 3, 1), date(2028, 2, 29)).status().code(),
              StatusCode::InvalidArgument);
}

TEST(ToDayIdx, MaximumSpanIsFirstToLastSupportedDate) {
    // 1 January of year 1 to 31 December of year 9999. Complete years 1..9999 contain
    // 9999 * 365 = 3649635 days plus leap days: 9999 / 4 = 2499, minus 9999 / 100 = 99,
    // plus 9999 / 400 = 24 gives 2424 (integer division). Total 3649635 + 2424 = 3652059 days
    // up to 1 January of year 10000, so 31 December 9999 is 3652059 - 1 = 3652058.
    EXPECT_EQ(idx(date(1, 1, 1), date(9999, 12, 31)), 3652058);
}

// ---------------------------------------------------------------------------------------------
// Day index to date

TEST(ToDate, DayZeroIsTheStartDate) {
    EXPECT_EQ(at(date(2028, 1, 1), 0), date(2028, 1, 1));
    EXPECT_EQ(at(date(2027, 12, 31), 0), date(2027, 12, 31));
}

TEST(ToDate, MonthEndsInALeapYear) {
    const CivilDate start = date(2028, 1, 1);
    EXPECT_EQ(at(start, 30), date(2028, 1, 31));  // 31 - 1
    EXPECT_EQ(at(start, 31), date(2028, 2, 1));
    EXPECT_EQ(at(start, 58), date(2028, 2, 28));  // 31 + 27
    EXPECT_EQ(at(start, 59), date(2028, 2, 29));
    EXPECT_EQ(at(start, 60), date(2028, 3, 1));
    EXPECT_EQ(at(start, 90), date(2028, 3, 31));    // 91 - 1
    EXPECT_EQ(at(start, 120), date(2028, 4, 30));   // 121 - 1
    EXPECT_EQ(at(start, 151), date(2028, 5, 31));   // 152 - 1
    EXPECT_EQ(at(start, 181), date(2028, 6, 30));   // 182 - 1
    EXPECT_EQ(at(start, 212), date(2028, 7, 31));   // 213 - 1
    EXPECT_EQ(at(start, 243), date(2028, 8, 31));   // 244 - 1
    EXPECT_EQ(at(start, 273), date(2028, 9, 30));   // 274 - 1
    EXPECT_EQ(at(start, 304), date(2028, 10, 31));  // 305 - 1
    EXPECT_EQ(at(start, 334), date(2028, 11, 30));  // 335 - 1
    EXPECT_EQ(at(start, 365), date(2028, 12, 31));  // 366 - 1
    EXPECT_EQ(at(start, 366), date(2029, 1, 1));    // 2028 has 366 days
}

TEST(ToDate, ThirtyFirstOfDecemberToFirstOfJanuary) {
    const CivilDate start = date(2027, 12, 31);
    EXPECT_EQ(at(start, 1), date(2028, 1, 1));
    EXPECT_EQ(at(start, 60), date(2028, 2, 29));  // 1 + 59
    EXPECT_EQ(at(start, 61), date(2028, 3, 1));
}

TEST(ToDate, FebruaryInCenturyYears) {
    EXPECT_EQ(at(date(1900, 2, 28), 1), date(1900, 3, 1));  // no 29 February in 1900
    EXPECT_EQ(at(date(2100, 2, 28), 1), date(2100, 3, 1));
    EXPECT_EQ(at(date(2000, 2, 28), 1), date(2000, 2, 29));
    EXPECT_EQ(at(date(2000, 2, 28), 2), date(2000, 3, 1));
    EXPECT_EQ(at(date(2400, 2, 28), 1), date(2400, 2, 29));
}

TEST(ToDate, CenturyAndCycleSpans) {
    EXPECT_EQ(at(date(1900, 1, 1), 36524), date(2000, 1, 1));  // see ToDayIdx tests
    EXPECT_EQ(at(date(2000, 1, 1), 36525), date(2100, 1, 1));
    EXPECT_EQ(at(date(1600, 1, 1), 146097), date(2000, 1, 1));
    EXPECT_EQ(at(date(1970, 1, 1), 10957), date(2000, 1, 1));
    EXPECT_EQ(at(date(1970, 1, 1), 11017), date(2000, 3, 1));
}

TEST(ToDate, AcceptsTheLastSupportedDateAndRejectsTheNext) {
    const CivilDate start = date(1, 1, 1);
    EXPECT_EQ(at(start, 3652058), date(9999, 12, 31));  // see MaximumSpanIsFirstToLastSupportedDate
    EXPECT_EQ(to_date(start, DayIdx{3652059}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(to_date(date(9999, 12, 31), DayIdx{1}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(at(date(9999, 12, 31), 0), date(9999, 12, 31));
}

TEST(ToDate, RejectsAnInvalidDayIndex) {
    const CivilDate start = date(2028, 1, 1);
    EXPECT_EQ(to_date(start, DayIdx{-1}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(to_date(start, DayIdx{}).status().code(), StatusCode::InvalidArgument);
}

TEST(ToDate, RejectsTheLargestDayIndexWithoutOverflowing) {
    const CivilDate start = date(2028, 1, 1);
    EXPECT_EQ(to_date(start, DayIdx{std::numeric_limits<std::int32_t>::max()}).status().code(),
              StatusCode::InvalidArgument);  // 2^31 - 1 days is about 5.9 million years
}

// ---------------------------------------------------------------------------------------------
// Round trips over a whole year, checked against a hand-written month-length table

namespace {

// True when `next` is the calendar day after `previous`: the next day number in the same month, or
// the 1st of the following month (or year) after a month's last day.
bool is_next_calendar_day(const CivilDate& previous, const CivilDate& next) {
    if (next.year() == previous.year() && next.month() == previous.month()) {
        return next.day() == previous.day() + 1;
    }
    return next.day() == 1 &&
           previous.day() == days_in_month(previous.year(), previous.month()).value();
}

// Checks one date both ways: to_day_idx gives `expected_index`, and to_date gives the date back.
void expect_round_trip(const CivilDate& start, const CivilDate& d, std::int32_t expected_index) {
    const auto index = to_day_idx(start, d);
    ASSERT_TRUE(index.ok()) << d.year() << "-" << d.month() << "-" << d.day();
    EXPECT_EQ(index.value().value(), expected_index)
        << d.year() << "-" << d.month() << "-" << d.day();
    const auto back = to_date(start, index.value());
    ASSERT_TRUE(back.ok());
    EXPECT_EQ(back.value(), d) << "round trip of day " << expected_index;
}

// Walks every day of `year` in calendar order using a month-length table written out by hand
// (not the engine's), and checks every date against a running counter.
void expect_whole_year_round_trips(std::int32_t year, const std::array<std::int32_t, 12>& lengths,
                                   std::int32_t expected_days) {
    const CivilDate start = date(year, 1, 1);
    std::int32_t counter = 0;
    for (std::int32_t month = 1; month <= 12; ++month) {
        const std::int32_t length = lengths[static_cast<std::size_t>(month - 1)];
        for (std::int32_t day = 1; day <= length; ++day) {
            expect_round_trip(start, date(year, month, day), counter);
            ++counter;
        }
    }
    EXPECT_EQ(counter, expected_days);
    // The day after the last day of the year is 1 January of the next year.
    EXPECT_EQ(at(start, counter), date(year + 1, 1, 1));
}

// to_date then to_day_idx returns every index 0..last unchanged.
void expect_index_round_trips(const CivilDate& start, std::int32_t last) {
    for (std::int32_t day = 0; day <= last; ++day) {
        const auto back = to_date(start, DayIdx{day});
        ASSERT_TRUE(back.ok()) << "day " << day;
        EXPECT_EQ(to_day_idx(start, back.value()).value(), DayIdx{day});
    }
}

}  // namespace

TEST(DateRoundTrip, EveryDayOfALeapYear) {
    // 31 + 29 + 31 + 30 + 31 + 30 + 31 + 31 + 30 + 31 + 30 + 31 = 366
    expect_whole_year_round_trips(2028, {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}, 366);
}

TEST(DateRoundTrip, EveryDayOfAnOrdinaryYear) {
    // 31 + 28 + 31 + 30 + 31 + 30 + 31 + 31 + 30 + 31 + 30 + 31 = 365
    expect_whole_year_round_trips(2027, {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}, 365);
}

TEST(DateRoundTrip, EveryDayOfACenturyYearThatIsNotLeap) {
    expect_whole_year_round_trips(1900, {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}, 365);
}

TEST(DateRoundTrip, EveryDayOfACenturyYearThatIsLeap) {
    expect_whole_year_round_trips(2000, {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}, 366);
}

TEST(DateRoundTrip, AStartInTheMiddleOfTheYearCrossingTheYearEnd) {
    // Start 2027-07-01. The span 2027-07-01 .. 2028-06-30 includes 29 February 2028:
    // Jul 31 + Aug 31 + Sep 30 + Oct 31 + Nov 30 + Dec 31 = 184 days in 2027, then
    // Jan 31 + Feb 29 + Mar 31 + Apr 30 + May 31 + Jun 30 = 182 days in 2028; 184 + 182 = 366.
    const CivilDate start = date(2027, 7, 1);
    EXPECT_EQ(idx(start, date(2028, 6, 30)), 365);  // the last day of the span: 366 - 1
    EXPECT_EQ(idx(start, date(2028, 7, 1)), 366);
    expect_index_round_trips(start, 366);
}

TEST(DateRoundTrip, ConsecutiveDaysAreConsecutiveDates) {
    // Every day index in 2028 maps to a date exactly one calendar day after the previous one:
    // either the next day number in the same month, or the 1st of the next month or year.
    const CivilDate start = date(2028, 1, 1);
    CivilDate previous = at(start, 0);
    for (std::int32_t day = 1; day <= 365; ++day) {
        const CivilDate current = at(start, day);
        EXPECT_TRUE(is_next_calendar_day(previous, current)) << "day " << day;
        previous = current;
    }
}

// Every supported date, in order, against a running counter. The walk uses its own month lengths
// and leap rule (written here, not the engine's), so it is an independent check of the whole range:
// day index 0 is 0001-01-01 and each next calendar day adds one, ending at 9999-12-31.
TEST(DateRoundTrip, EveryDateFromYear1To9999InOrder) {
    const CivilDate start = date(1, 1, 1);
    constexpr std::array<std::int32_t, 12> lengths{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    std::int32_t counter = 0;
    std::int32_t mismatches = 0;
    for (std::int32_t year = 1; year <= 9999; ++year) {
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        for (std::int32_t month = 1; month <= 12; ++month) {
            const std::int32_t length =
                lengths[static_cast<std::size_t>(month - 1)] + (month == 2 && leap ? 1 : 0);
            for (std::int32_t day = 1; day <= length; ++day) {
                const CivilDate d = date(year, month, day);
                const auto index = to_day_idx(start, d);
                const auto back = to_date(start, DayIdx{counter});
                if (!index.ok() || index.value() != DayIdx{counter} || !back.ok() ||
                    back.value() != d) {
                    ++mismatches;
                }
                ++counter;
            }
        }
    }
    EXPECT_EQ(mismatches, 0);
    // 9999 * 365 = 3649635, plus leap days 9999 / 4 - 9999 / 100 + 9999 / 400 = 2499 - 99 + 24 =
    // 2424.
    EXPECT_EQ(counter, 3652059);
}
