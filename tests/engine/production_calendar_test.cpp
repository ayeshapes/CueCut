#include "cuecut/engine/production_calendar.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using cuecut::engine::DayIdx;
using cuecut::engine::DaylightPeriod;
using cuecut::engine::DayRange;
using cuecut::engine::ExceptionalWorkingDay;
using cuecut::engine::Interval;
using cuecut::engine::MealBreak;
using cuecut::engine::Minute;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::StatusCode;
using cuecut::engine::Weekday;
using cuecut::engine::weekday_name;
using cuecut::engine::WeekdayHours;

namespace {

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }
Interval minutes(int start, int end) {
    return Interval::create(Minute{start}, Minute{end}).value();
}
constexpr int hm(int hour, int minute = 0) { return hour * 60 + minute; }

std::vector<DayIdx> day_list(const std::vector<int>& values) {
    std::vector<DayIdx> out;
    out.reserve(values.size());
    for (const int value : values) {
        out.emplace_back(value);
    }
    return out;
}

// The ticket's example. Day 0 is a Monday.
//   Mon, Tue  07:00-17:00  (10 hours)
//   Wed       off
//   Thu       08:00-16:00  (8 hours)
//   Fri       08:00-13:00  (a short day, 5 hours)
//   Sat, Sun  off, except day 5 (the first Saturday) 09:00-15:00 (6 hours)
ProductionCalendar::Spec example_spec() {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    spec.weekly_hours = {
        {Weekday::Monday, minutes(hm(7), hm(17))},
        {Weekday::Tuesday, minutes(hm(7), hm(17))},
        {Weekday::Thursday, minutes(hm(8), hm(16))},
        {Weekday::Friday, minutes(hm(8), hm(13))},
    };
    spec.exceptional_working_days = {{DayIdx{5}, minutes(hm(9), hm(15))}};
    return spec;
}

ProductionCalendar make_calendar(ProductionCalendar::Spec spec) {
    return ProductionCalendar::create(std::move(spec)).value();
}

// Monday-to-Friday 08:00-18:00, the base for the override and meal tests.
ProductionCalendar::Spec weekdays_spec() {
    ProductionCalendar::Spec spec;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        spec.weekly_hours.push_back({weekday, minutes(hm(8), hm(18))});
    }
    return spec;
}

MealBreak lunch() { return MealBreak{hm(12), hm(14), 60}; }

// The message of the error create() returns for `spec`, or "<no error>".
std::string create_error_message(ProductionCalendar::Spec spec) {
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    return result.ok() ? "<no error>" : result.status().message();
}

std::string meal_error_message(MealBreak meal) {
    ProductionCalendar::Spec spec = example_spec();
    spec.meal_breaks = {meal};
    return create_error_message(std::move(spec));
}

}  // namespace

// --- The example from the ticket -------------------------------------------

TEST(ProductionCalendarExample, ListsTheWorkingDaysOfTheFirstWeek) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto result = calendar.list_working_days(DayIdx{0}, DayIdx{7});
    ASSERT_TRUE(result.ok());
    // Mon, Tue, Thu, Fri and the exceptional Saturday; not Wed, not Sun.
    EXPECT_EQ(result.value(), day_list({0, 1, 3, 4, 5}));
}

TEST(ProductionCalendarExample, ExceptionalSaturdayAppliesToThatSaturdayOnly) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto result = calendar.list_working_days(DayIdx{0}, DayIdx{14});
    ASSERT_TRUE(result.ok());
    // Second week: Mon 7, Tue 8, Thu 10, Fri 11. Saturday 12 is off.
    EXPECT_EQ(result.value(), day_list({0, 1, 3, 4, 5, 7, 8, 10, 11}));
    EXPECT_TRUE(calendar.is_working_day(DayIdx{5}));
    EXPECT_FALSE(calendar.is_working_day(DayIdx{12}));
}

TEST(ProductionCalendarExample, GivesEachDayItsCapacityInMinutes) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 600);  // Mon, 10 h
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{1}), 600);  // Tue, 10 h
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{2}), 0);    // Wed off
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{3}), 480);  // Thu, 8 h
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{4}), 300);  // short Fri, 5 h
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{5}), 360);  // exceptional Sat, 6 h
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{6}), 0);    // Sun off
}

TEST(ProductionCalendarExample, GivesEachWorkingDayItsHours) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    EXPECT_EQ(calendar.windows_for_day(DayIdx{0}), (std::vector<Interval>{minutes(hm(7), hm(17))}));
    EXPECT_EQ(calendar.windows_for_day(DayIdx{3}), (std::vector<Interval>{minutes(hm(8), hm(16))}));
    EXPECT_EQ(calendar.windows_for_day(DayIdx{4}), (std::vector<Interval>{minutes(hm(8), hm(13))}));
    EXPECT_EQ(calendar.windows_for_day(DayIdx{5}), (std::vector<Interval>{minutes(hm(9), hm(15))}));
    EXPECT_TRUE(calendar.windows_for_day(DayIdx{2}).empty());
    EXPECT_TRUE(calendar.windows_for_day(DayIdx{6}).empty());
}

// --- Weekdays ---------------------------------------------------------------

TEST(ProductionCalendarWeekday, FollowsTheWeekdayOfDayZero) {
    ProductionCalendar::Spec spec = example_spec();
    spec.exceptional_working_days.clear();
    spec.day_zero_weekday = Weekday::Wednesday;
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.weekday_of(DayIdx{0}), std::optional<Weekday>{Weekday::Wednesday});
    EXPECT_EQ(calendar.weekday_of(DayIdx{4}), std::optional<Weekday>{Weekday::Sunday});
    EXPECT_EQ(calendar.weekday_of(DayIdx{5}), std::optional<Weekday>{Weekday::Monday});
    // Day 0 is a Wednesday, which is off; day 5 is a Monday, which works.
    EXPECT_FALSE(calendar.is_working_day(DayIdx{0}));
    EXPECT_TRUE(calendar.is_working_day(DayIdx{5}));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{5}), 600);
}

TEST(ProductionCalendarWeekday, DoesNotOverflowOnTheLargestDay) {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Sunday;
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    const std::int32_t largest = std::numeric_limits<std::int32_t>::max();
    // 2147483647 mod 7 = 1, so a Sunday (6) start lands on (6 + 1) mod 7 = Monday.
    EXPECT_EQ(calendar.weekday_of(DayIdx{largest}), std::optional<Weekday>{Weekday::Monday});
}

TEST(ProductionCalendarWeekday, NamesEveryWeekday) {
    EXPECT_EQ(weekday_name(Weekday::Monday), "Monday");
    EXPECT_EQ(weekday_name(Weekday::Sunday), "Sunday");
    EXPECT_EQ(weekday_name(static_cast<Weekday>(9)), "Unknown");
}

TEST(ProductionCalendarCreate, AcceptsAnEmptyConfigurationWithNoWorkingDays) {
    const ProductionCalendar calendar = make_calendar({});
    const auto result = calendar.list_working_days(DayIdx{0}, DayIdx{30});
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().empty());
    EXPECT_EQ(calendar.max_daily_working_minutes(), std::nullopt);
    EXPECT_EQ(calendar.overtime_limit_minutes(), 0);
    EXPECT_EQ(calendar.min_turnaround_minutes(), 0);
    EXPECT_EQ(calendar.buffers().setup_minutes, 0);
    EXPECT_EQ(calendar.buffers().transition_minutes, 0);
}

TEST(ProductionCalendarCreate, StoresTheLimitsAndBuffersItWasGiven) {
    ProductionCalendar::Spec spec = example_spec();
    spec.max_daily_working_minutes = 720;
    spec.overtime_limit_minutes = 90;
    spec.min_turnaround_minutes = 600;
    spec.buffers.setup_minutes = 45;
    spec.buffers.transition_minutes = 20;
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.max_daily_working_minutes(), std::optional<int>{720});
    EXPECT_EQ(calendar.overtime_limit_minutes(), 90);
    EXPECT_EQ(calendar.min_turnaround_minutes(), 600);
    EXPECT_EQ(calendar.buffers().setup_minutes, 45);
    EXPECT_EQ(calendar.buffers().transition_minutes, 20);
}

TEST(ProductionCalendarCreate, StoresListsInCanonicalOrder) {
    ProductionCalendar::Spec spec;
    spec.weekly_hours = {{Weekday::Friday, minutes(hm(8), hm(13))},
                         {Weekday::Monday, minutes(hm(7), hm(17))}};
    spec.non_working_dates = {days(10, 12), days(1, 3), days(3, 5)};
    spec.exceptional_working_days = {{DayIdx{9}, minutes(hm(9), hm(15))},
                                     {DayIdx{6}, minutes(hm(9), hm(15))}};
    spec.meal_breaks = {MealBreak{hm(18), hm(19), 30}, lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.weekly_hours()[0].weekday, Weekday::Monday);
    EXPECT_EQ(calendar.weekly_hours()[1].weekday, Weekday::Friday);
    EXPECT_EQ(calendar.non_working_dates(), (std::vector<DayRange>{days(1, 5), days(10, 12)}));
    EXPECT_EQ(calendar.exceptional_working_days()[0].day, DayIdx{6});
    EXPECT_EQ(calendar.exceptional_working_days()[1].day, DayIdx{9});
    EXPECT_EQ(calendar.meal_breaks()[0].earliest_start, hm(12));
}

// --- Exceptions override weekdays -------------------------------------------

TEST(ProductionCalendarExceptions, NonWorkingDateTurnsOffANormalWorkingDay) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.non_working_dates = {days(7, 8)};  // the second Monday, a holiday
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_TRUE(calendar.is_working_day(DayIdx{0}));
    EXPECT_FALSE(calendar.is_working_day(DayIdx{7}));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{7}), 0);
    EXPECT_TRUE(calendar.windows_for_day(DayIdx{7}).empty());
    EXPECT_TRUE(calendar.is_working_day(DayIdx{8}));
}

TEST(ProductionCalendarExceptions, NonWorkingRangeCoversEveryDayInIt) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.non_working_dates = {days(0, 5)};  // the whole first working week
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    const auto result = calendar.list_working_days(DayIdx{0}, DayIdx{10});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), day_list({7, 8, 9}));
}

TEST(ProductionCalendarExceptions, ExceptionalDateTurnsOnANormallyOffDay) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.exceptional_working_days = {{DayIdx{6}, minutes(hm(10), hm(14))}};  // a Sunday
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_TRUE(calendar.is_working_day(DayIdx{6}));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{6}), 240);
    EXPECT_FALSE(calendar.is_working_day(DayIdx{13}));
}

TEST(ProductionCalendarExceptions, ExceptionalDateReplacesTheHoursOfANormalWorkingDay) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.exceptional_working_days = {{DayIdx{1}, minutes(hm(6), hm(12))}};  // a Tuesday
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.windows_for_day(DayIdx{1}), (std::vector<Interval>{minutes(hm(6), hm(12))}));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{1}), 360);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{8}), 600);  // next Tuesday unchanged
}

TEST(ProductionCalendarExceptions, RejectsADayThatIsBothNonWorkingAndExceptional) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.non_working_dates = {days(4, 8)};
    spec.exceptional_working_days = {{DayIdx{5}, minutes(hm(9), hm(15))}};
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().message(),
              "exceptional working day is also a non-working date; remove it from one of them");
    EXPECT_EQ(result.status().context().value_or(""), "production calendar: day=5");
}

TEST(ProductionCalendarExceptions, RejectsTheSameExceptionalDayTwice) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.exceptional_working_days = {{DayIdx{5}, minutes(hm(9), hm(15))},
                                     {DayIdx{5}, minutes(hm(10), hm(12))}};
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(), "exceptional working day must not be listed twice");
}

// --- Meal breaks ------------------------------------------------------------

TEST(ProductionCalendarMeals, ReduceCapacityOnAFullDay) {
    ProductionCalendar::Spec spec = weekdays_spec();  // 10 h
    spec.meal_breaks = {lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.meal_minutes_for_day(DayIdx{0}), 60);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 540);
}

TEST(ProductionCalendarMeals, ReduceCapacityByEveryMealThatFits) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.meal_breaks = {MealBreak{hm(17), hm(17, 30), 30}, lunch()};  // out of order on purpose
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.meal_minutes_for_day(DayIdx{0}), 90);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 510);
}

TEST(ProductionCalendarMeals, AreNotTakenOnADayTooShortToHoldThem) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.weekly_hours = {{Weekday::Monday, minutes(hm(8), hm(11))}};  // ends before lunch can start
    spec.meal_breaks = {lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.meal_minutes_for_day(DayIdx{0}), 0);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 180);
}

TEST(ProductionCalendarMeals, AreTakenWhenTheyFitExactlyAtTheEndOfTheDay) {
    ProductionCalendar::Spec spec;
    spec.weekly_hours = {{Weekday::Monday, minutes(hm(8), hm(13))}};  // lunch 12:00-13:00 fits
    spec.meal_breaks = {lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 240);

    ProductionCalendar::Spec one_minute_short;
    one_minute_short.weekly_hours = {{Weekday::Monday, minutes(hm(8), hm(12, 59))}};
    one_minute_short.meal_breaks = {lunch()};
    EXPECT_EQ(make_calendar(std::move(one_minute_short)).day_capacity_minutes(DayIdx{0}), 299);
}

TEST(ProductionCalendarMeals, AreNotTakenWhenTheDayStartsAfterTheirLatestStart) {
    ProductionCalendar::Spec spec;
    spec.weekly_hours = {{Weekday::Monday, minutes(hm(15), hm(22))}};  // lunch must start by 14:00
    spec.meal_breaks = {lunch()};
    EXPECT_EQ(make_calendar(std::move(spec)).day_capacity_minutes(DayIdx{0}), 420);
}

TEST(ProductionCalendarMeals, AreTakenWhenTheDayStartsInsideTheirStartWindow) {
    ProductionCalendar::Spec spec;
    spec.weekly_hours = {{Weekday::Monday, minutes(hm(13), hm(22))}};  // can start 13:00-14:00
    spec.meal_breaks = {lunch()};
    EXPECT_EQ(make_calendar(std::move(spec)).day_capacity_minutes(DayIdx{0}), 480);
}

TEST(ProductionCalendarMeals, NeverOverlapEachOther) {
    ProductionCalendar::Spec spec = weekdays_spec();
    // Two meals that can only start at 12:00: the second cannot follow the first.
    spec.meal_breaks = {MealBreak{hm(12), hm(12), 60}, MealBreak{hm(12), hm(12), 60}};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.meal_minutes_for_day(DayIdx{0}), 60);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 540);
}

TEST(ProductionCalendarMeals, GiveTheSameCapacityWhateverTheInputOrder) {
    const MealBreak dinner{hm(17), hm(17, 30), 30};
    ProductionCalendar::Spec forward = weekdays_spec();
    forward.meal_breaks = {lunch(), dinner};
    ProductionCalendar::Spec backward = weekdays_spec();
    backward.meal_breaks = {dinner, lunch()};
    EXPECT_EQ(make_calendar(std::move(forward)).day_capacity_minutes(DayIdx{0}),
              make_calendar(std::move(backward)).day_capacity_minutes(DayIdx{0}));
}

TEST(ProductionCalendarMeals, DoNotCutTheWorkingWindow) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.meal_breaks = {lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.windows_for_day(DayIdx{0}), (std::vector<Interval>{minutes(hm(8), hm(18))}));
}

TEST(ProductionCalendarMeals, ApplyToExceptionalDaysToo) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.meal_breaks = {lunch()};
    spec.exceptional_working_days = {{DayIdx{5}, minutes(hm(9), hm(17))}};
    EXPECT_EQ(make_calendar(std::move(spec)).day_capacity_minutes(DayIdx{5}), 420);
}

TEST(ProductionCalendarMeals, GiveNothingOnANonWorkingDay) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.meal_breaks = {lunch()};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.meal_minutes_for_day(DayIdx{5}), 0);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{5}), 0);
}

// --- Maximum daily working minutes ------------------------------------------

TEST(ProductionCalendarCapacity, IsCappedByMaximumDailyWorkingMinutes) {
    ProductionCalendar::Spec spec = example_spec();
    spec.max_daily_working_minutes = 540;
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{0}), 540);  // 600 capped
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{3}), 480);  // under the cap
}

TEST(ProductionCalendarCapacity, CapsTheTimeLeftAfterMeals) {
    ProductionCalendar::Spec spec = weekdays_spec();
    spec.meal_breaks = {lunch()};
    spec.max_daily_working_minutes = 500;
    EXPECT_EQ(make_calendar(std::move(spec)).day_capacity_minutes(DayIdx{0}), 500);  // 540 capped
}

TEST(ProductionCalendarCapacity, IsZeroForAnInvalidDay) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{}), 0);
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{-4}), 0);
    EXPECT_FALSE(calendar.is_working_day(DayIdx{}));
    EXPECT_TRUE(calendar.windows_for_day(DayIdx{-1}).empty());
    EXPECT_EQ(calendar.weekday_of(DayIdx{-1}), std::nullopt);
}

// --- listWorkingDays --------------------------------------------------------

TEST(ProductionCalendarListWorkingDays, ExcludesTheEndDay) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto result = calendar.list_working_days(DayIdx{0}, DayIdx{5});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), day_list({0, 1, 3, 4}));  // day 5 is the end, not included
}

TEST(ProductionCalendarListWorkingDays, IncludesTheStartDay) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto result = calendar.list_working_days(DayIdx{3}, DayIdx{6});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), day_list({3, 4, 5}));
}

TEST(ProductionCalendarListWorkingDays, IsEmptyForAnEmptyRange) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto result = calendar.list_working_days(DayIdx{3}, DayIdx{3});
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().empty());
}

TEST(ProductionCalendarListWorkingDays, RejectsAReversedOrInvalidRange) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    const auto reversed = calendar.list_working_days(DayIdx{5}, DayIdx{2});
    ASSERT_FALSE(reversed.ok());
    EXPECT_EQ(reversed.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(reversed.status().message(), "working day range must satisfy 0 <= from <= to");
    EXPECT_EQ(reversed.status().context().value_or(""), "production calendar: from=5, to=2");
    EXPECT_FALSE(calendar.list_working_days(DayIdx{-1}, DayIdx{5}).ok());
    EXPECT_FALSE(calendar.list_working_days(DayIdx{0}, DayIdx{}).ok());
}

// --- Invalid configurations -------------------------------------------------

TEST(ProductionCalendarCreate, RejectsWeekdayHoursThatEndWhenTheyStart) {
    ProductionCalendar::Spec spec = example_spec();
    spec.weekly_hours[3].hours = minutes(hm(8), hm(8));  // Friday
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(),
              "Friday working hours: end time equals start time; the window is empty");
}

TEST(ProductionCalendarCreate, AcceptsHoursRunningToMidnight) {
    ProductionCalendar::Spec spec;
    spec.weekly_hours = {{Weekday::Friday, minutes(hm(18), 1440)}};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.day_capacity_minutes(DayIdx{4}), 360);
}

TEST(ProductionCalendarCreate, RejectsAWeekdayListedTwice) {
    ProductionCalendar::Spec spec = example_spec();
    spec.weekly_hours.push_back({Weekday::Monday, minutes(hm(9), hm(12))});
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().message(), "weekday must not be listed twice");
    EXPECT_EQ(result.status().context().value_or(""), "production calendar: weekday=Monday");
}

TEST(ProductionCalendarCreate, RejectsAnUnknownWeekday) {
    ProductionCalendar::Spec spec = example_spec();
    spec.weekly_hours[0].weekday = static_cast<Weekday>(7);
    EXPECT_EQ(ProductionCalendar::create(std::move(spec)).status().message(),
              "weekday must be Monday to Sunday");

    ProductionCalendar::Spec day_zero = example_spec();
    day_zero.day_zero_weekday = static_cast<Weekday>(200);
    EXPECT_EQ(ProductionCalendar::create(std::move(day_zero)).status().message(),
              "weekday of day 0 must be Monday to Sunday");
}

TEST(ProductionCalendarCreate, RejectsAnInvalidExceptionalDay) {
    ProductionCalendar::Spec spec = example_spec();
    spec.exceptional_working_days = {{DayIdx{-2}, minutes(hm(9), hm(15))}};
    EXPECT_EQ(ProductionCalendar::create(std::move(spec)).status().message(),
              "exceptional working day must be a valid day");
}

TEST(ProductionCalendarCreate, RejectsMalformedMealBreaks) {
    EXPECT_EQ(meal_error_message({hm(14), hm(12), 60}),
              "meal break latest start is before its earliest start");
    EXPECT_EQ(meal_error_message({hm(12), hm(14), 0}), "meal break length must be positive");
    EXPECT_EQ(meal_error_message({hm(12), hm(14), -5}), "meal break length must be positive");
    EXPECT_EQ(meal_error_message({-1, hm(14), 60}),
              "meal break start times must be between 0 and 1440 minutes");
    EXPECT_EQ(meal_error_message({hm(12), 1500, 60}),
              "meal break start times must be between 0 and 1440 minutes");
    EXPECT_EQ(meal_error_message({hm(12), hm(23, 30), 60}),
              "meal break must end by midnight (latest start + length)");
}

TEST(ProductionCalendarCreate, NamesTheOffendingMealBreak) {
    ProductionCalendar::Spec spec = example_spec();
    spec.meal_breaks = {lunch(), MealBreak{hm(14), hm(12), 60}};
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().context().value_or(""),
              "production calendar: meal_breaks[1]: earliest_start=840, latest_start=720, "
              "length_minutes=60");
}

TEST(ProductionCalendarCreate, RejectsALimitOrBufferOutsideItsRange) {
    ProductionCalendar::Spec cap_zero = example_spec();
    cap_zero.max_daily_working_minutes = 0;
    EXPECT_EQ(create_error_message(std::move(cap_zero)),
              "maximum daily working minutes must be between 1 and 1440 minutes");

    ProductionCalendar::Spec cap_huge = example_spec();
    cap_huge.max_daily_working_minutes = 1441;
    EXPECT_EQ(create_error_message(std::move(cap_huge)),
              "maximum daily working minutes must be between 1 and 1440 minutes");

    ProductionCalendar::Spec overtime = example_spec();
    overtime.overtime_limit_minutes = -1;
    EXPECT_EQ(create_error_message(std::move(overtime)),
              "overtime limit must be between 0 and 1440 minutes");

    ProductionCalendar::Spec turnaround = example_spec();
    turnaround.min_turnaround_minutes = 1441;
    EXPECT_EQ(create_error_message(std::move(turnaround)),
              "minimum turnaround must be between 0 and 1440 minutes");

    ProductionCalendar::Spec setup = example_spec();
    setup.buffers.setup_minutes = -10;
    EXPECT_EQ(create_error_message(std::move(setup)),
              "setup buffer must be between 0 and 1440 minutes");

    ProductionCalendar::Spec transition = example_spec();
    transition.buffers.transition_minutes = 5000;
    EXPECT_EQ(create_error_message(std::move(transition)),
              "transition buffer must be between 0 and 1440 minutes");
}

// --- Sunrise and sunset (daylight periods) ---------------------------------

namespace {

DaylightPeriod period(int first_day, int end_day, int sunrise, int sunset) {
    return DaylightPeriod{days(first_day, end_day), minutes(sunrise, sunset)};
}

// Two adjacent periods, written out of order on purpose.
//   days 0..9   sunrise 06:00 (360), sunset 20:00 (1200)
//   days 10..19 sunrise 06:30 (390), sunset 19:30 (1170)
ProductionCalendar::Spec daylight_spec() {
    ProductionCalendar::Spec spec = example_spec();
    spec.daylight_periods = {period(10, 20, 390, 1170), period(0, 10, 360, 1200)};
    return spec;
}

std::string overlap_error(std::vector<DaylightPeriod> periods) {
    ProductionCalendar::Spec spec = example_spec();
    spec.daylight_periods = std::move(periods);
    return create_error_message(std::move(spec));
}

}  // namespace

TEST(ProductionCalendarDaylight, HasNoDaylightByDefault) {
    const ProductionCalendar calendar = make_calendar(example_spec());
    EXPECT_TRUE(calendar.daylight_periods().empty());
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{0}), std::nullopt);
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{1000}), std::nullopt);
}

TEST(ProductionCalendarDaylight, LooksUpTheIntervalOfADay) {
    const ProductionCalendar calendar = make_calendar(daylight_spec());
    // Day 4 is inside days 0..9: [360, 1200) = 06:00 to 20:00.
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{4}), minutes(360, 1200));
    // Day 15 is inside days 10..19: [390, 1170) = 06:30 to 19:30.
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{15}), minutes(390, 1170));
}

TEST(ProductionCalendarDaylight, RangeEndsAreHalfOpen) {
    const ProductionCalendar calendar = make_calendar(daylight_spec());
    // [0, 10) holds days 0 and 9 but not 10; [10, 20) holds 10 and 19 but not 20.
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{0}), minutes(360, 1200));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{9}), minutes(360, 1200));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{10}), minutes(390, 1170));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{19}), minutes(390, 1170));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{20}), std::nullopt);
}

TEST(ProductionCalendarDaylight, GivesNothingForADayInAGapOrInvalid) {
    ProductionCalendar::Spec spec = example_spec();
    spec.daylight_periods = {period(0, 5, 360, 1200), period(7, 9, 400, 1100)};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    // Days 5 and 6 fall between [0, 5) and [7, 9); day 9 is the end of the last one.
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{4}), minutes(360, 1200));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{5}), std::nullopt);
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{6}), std::nullopt);
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{7}), minutes(400, 1100));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{9}), std::nullopt);
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{-1}), std::nullopt);
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{}), std::nullopt);
}

TEST(ProductionCalendarDaylight, AppliesToNonWorkingDaysToo) {
    // Day 2 is a Wednesday, which the example calendar does not work; the sun still rises.
    const ProductionCalendar calendar = make_calendar(daylight_spec());
    ASSERT_FALSE(calendar.is_working_day(DayIdx{2}));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{2}), minutes(360, 1200));
}

TEST(ProductionCalendarDaylight, KeepsThePeriodsSortedByFirstDay) {
    const ProductionCalendar calendar = make_calendar(daylight_spec());
    ASSERT_EQ(calendar.daylight_periods().size(), 2U);
    EXPECT_EQ(calendar.daylight_periods()[0].days, days(0, 10));
    EXPECT_EQ(calendar.daylight_periods()[1].days, days(10, 20));
}

TEST(ProductionCalendarDaylight, AcceptsTheWholeDayAndTheShortestDay) {
    ProductionCalendar::Spec spec = example_spec();
    // [0, 1440): sunrise exactly 0, sunset exactly 1440, both at their limits.
    // [1439, 1440): one minute of light, sunrise = sunset - 1.
    spec.daylight_periods = {period(0, 1, 0, 1440), period(1, 2, 1439, 1440)};
    const ProductionCalendar calendar = make_calendar(std::move(spec));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{0}), minutes(0, 1440));
    EXPECT_EQ(calendar.daylight_for_day(DayIdx{1}), minutes(1439, 1440));
}

TEST(ProductionCalendarDaylight, RejectsSunriseEqualToSunset) {
    EXPECT_EQ(overlap_error({period(0, 5, 720, 720)}),
              "daylight on days 0 to 5: end time equals start time; the window is empty");
}

TEST(ProductionCalendarDaylight, RejectsAnEmptyDayRange) {
    EXPECT_EQ(overlap_error({period(3, 3, 360, 1200)}),
              "daylight period must cover at least one day");
}

TEST(ProductionCalendarDaylight, RejectsOverlappingRanges) {
    // [0, 10) and [9, 12) share day 9.
    EXPECT_EQ(overlap_error({period(0, 10, 360, 1200), period(9, 12, 360, 1200)}),
              "daylight periods must not overlap");
    // The same, given in the other order.
    EXPECT_EQ(overlap_error({period(9, 12, 360, 1200), period(0, 10, 360, 1200)}),
              "daylight periods must not overlap");
    // The same range twice, even with the same hours.
    EXPECT_EQ(overlap_error({period(0, 10, 360, 1200), period(0, 10, 360, 1200)}),
              "daylight periods must not overlap");
    // [0, 20) swallows [5, 6), and a third range after it does not hide the overlap.
    EXPECT_EQ(overlap_error(
                  {period(0, 20, 360, 1200), period(5, 6, 400, 1000), period(30, 31, 400, 1000)}),
              "daylight periods must not overlap");
}

TEST(ProductionCalendarDaylight, AcceptsRangesThatOnlyTouch) {
    // [0, 10) ends where [10, 12) starts: no shared day.
    EXPECT_EQ(overlap_error({period(0, 10, 360, 1200), period(10, 12, 360, 1200)}), "<no error>");
}

TEST(ProductionCalendarDaylight, OverlapErrorNamesBothRanges) {
    ProductionCalendar::Spec spec = example_spec();
    spec.daylight_periods = {period(0, 10, 360, 1200), period(9, 12, 360, 1200)};
    const Result<ProductionCalendar> result = ProductionCalendar::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""),
              "production calendar: days 0 to 10 and days 9 to 12");
}
