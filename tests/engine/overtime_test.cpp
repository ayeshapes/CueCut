#include "cuecut/engine/overtime.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/actor.hpp"
#include "cuecut/engine/actor_payment_rules.hpp"
#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/schedule.hpp"

// M4-09: overtime. Every expected number below is worked out by hand in the comment beside it
// (minor units, whole minutes). None is copied from the program's output.
//
// The world, unless a test says otherwise (USD, minor units):
//   calendar: day 0 is a Monday; Monday to Friday work 08:00 to 16:00, which is [480, 960), so
//     the regular day is 960 - 480 = 480 minutes; no meal, no daily cap; at most 120 minutes of
//     overtime, so a day may be at most 480 + 120 = 600 minutes long. Days 5 and 6 (Saturday and
//     Sunday) are not worked.
//   actors: 0 ANN and 1 BOB, both available on every day 0..7.
//   overtime terms: ANN 6000 an hour (100 a minute) at 150 percent;
//                   BOB 3600 an hour (60 a minute) at 200 percent.
//   overtime pay for m minutes at rate r and p percent = r * m * p / (60 * 100) = r * m * p / 6000.
//
// A scene's index is its position in `scene_actors`; the scene is called "S<index>".

using cuecut::engine::Actor;
using cuecut::engine::ActorIdx;
using cuecut::engine::ActorOvertime;
using cuecut::engine::ActorOvertimeTerms;
using cuecut::engine::ActorWork;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayOvertime;
using cuecut::engine::DayRange;
using cuecut::engine::Interval;
using cuecut::engine::Location;
using cuecut::engine::LocationIdx;
using cuecut::engine::Minute;
using cuecut::engine::Money;
using cuecut::engine::OvertimeCosting;
using cuecut::engine::OvertimePlan;
using cuecut::engine::PaymentConfigResult;
using cuecut::engine::PaymentRuleRegistry;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::Weekday;
using cuecut::engine::WeekdayHours;

namespace {

constexpr int kDays = 8;  // days 0..7: Monday to Monday
constexpr int kAnn = 0;
constexpr int kBob = 1;
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }

Interval interval(int start, int end) {
    return Interval::create(Minute{start}, Minute{end}).value();
}

// ---- The calendar
// --------------------------------------------------------------------------------

// Monday to Friday 08:00 to 16:00 (480 minutes), at most 120 minutes of overtime.
ProductionCalendar::Spec weekday_calendar() {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        spec.weekly_hours.push_back(WeekdayHours{weekday, interval(480, 960)});
    }
    spec.overtime_limit_minutes = 120;
    return spec;
}

// ---- The instance and the schedule
// -----------------------------------------------------------------

Location make_location() {
    Location::Spec spec;
    spec.external_id = "SET";
    spec.availability = {DayRange::create(DayIdx{0}, DayIdx{kDays}).value()};
    return Location::create(std::move(spec)).value();
}

Actor make_actor(std::string id) {
    Actor::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = {DayRange::create(DayIdx{0}, DayIdx{kDays}).value()};
    return Actor::create(std::move(spec)).value();
}

// An instance with actors ANN and BOB and one scene per entry of `scene_actors` (the indices of the
// actors in that scene), all at the one location SET.
ProblemInstance make_instance(const std::vector<std::vector<int>>& scene_actors,
                              ProductionCalendar::Spec calendar = weekday_calendar()) {
    std::vector<Scene> scenes;
    for (std::size_t i = 0; i < scene_actors.size(); ++i) {
        Scene scene;
        scene.external_id = "S" + std::to_string(i);
        scene.location = LocationIdx{0};
        scene.duration_minutes = 60;
        for (const int actor : scene_actors[i]) {
            scene.actors.emplace_back(actor);
        }
        scenes.push_back(std::move(scene));
    }
    std::vector<Actor> actors;
    actors.push_back(make_actor("ANN"));
    actors.push_back(make_actor("BOB"));
    std::vector<Location> locations;
    locations.push_back(make_location());
    ProblemInstance::Spec spec{std::move(scenes), std::move(actors), std::move(locations),
                               ProductionCalendar::create(std::move(calendar)).value(), kDays};
    return ProblemInstance::create(std::move(spec)).value();
}

// One scene placed on a day at [start, end).
struct Placed {
    int day;
    int scene;
    int start;
    int end;
};

// Slots are appended to their day in the order given, whatever their times.
Schedule make_schedule(std::int32_t scene_count, std::initializer_list<Placed> placed,
                       std::int32_t day_count = kDays) {
    Schedule schedule = Schedule::create(day_count, scene_count).value();
    for (const Placed& p : placed) {
        const auto position = static_cast<std::int32_t>(schedule.slots_of(DayIdx{p.day}).size());
        const Status status = schedule.add_scene(DayIdx{p.day}, position,
                                                 Slot{SceneIdx{p.scene}, p.start, p.end, false});
        EXPECT_TRUE(status.ok()) << status.to_string();
    }
    return schedule;
}

// ---- The costing
// -----------------------------------------------------------------------------------

ActorOvertimeTerms terms(int actor, std::int64_t rate, std::int64_t percent) {
    return ActorOvertimeTerms{ActorIdx{actor}, usd_money(rate), percent};
}

ActorOvertimeTerms ann() { return terms(kAnn, 6000, 150); }
ActorOvertimeTerms bob() { return terms(kBob, 3600, 200); }

OvertimeCosting costing_for(std::vector<ActorOvertimeTerms> with) {
    Result<OvertimeCosting> made = OvertimeCosting::create(usd(), std::move(with));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

// The plan. When pricing fails the failure is reported and the plan is empty, so the assertions
// that follow fail too instead of reading a plan that is not there.
OvertimePlan plan_of(const OvertimeCosting& costing, const Schedule& schedule,
                     const ProblemInstance& instance) {
    Result<OvertimePlan> result = costing.price(schedule, instance);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    if (!result.ok()) {
        return OvertimePlan{{}, {}, Money::zero(usd()), CostBreakdown{usd()}};
    }
    return std::move(result).value();
}

std::int64_t breakdown_total(const OvertimePlan& plan) {
    const Result<Money> total = plan.breakdown.total();
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

// The days of a schedule against a calendar, failing the test when they cannot be measured.
std::vector<DayOvertime> days_of(const Schedule& schedule, const ProductionCalendar::Spec& spec) {
    const ProductionCalendar calendar = ProductionCalendar::create(spec).value();
    Result<std::vector<DayOvertime>> result =
        cuecut::engine::compute_day_overtime(schedule, calendar);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    return result.ok() ? std::move(result).value() : std::vector<DayOvertime>{};
}

void expect_day(const DayOvertime& day, int index, int worked, int limit, int overtime) {
    EXPECT_EQ(day.day, DayIdx{index});
    EXPECT_EQ(day.worked_minutes, worked) << "day " << index;
    EXPECT_EQ(day.limit_minutes, limit) << "day " << index;
    EXPECT_EQ(day.overtime_minutes, overtime) << "day " << index;
}

void expect_line(const CostBreakdown& breakdown, std::size_t index, std::string_view actor, int day,
                 std::int64_t minor_units) {
    ASSERT_LT(index, breakdown.lines().size());
    const auto& line = breakdown.lines()[index];
    EXPECT_EQ(line.component(), CostComponent::Overtime) << "line " << index;
    EXPECT_EQ(line.resource_id(), actor) << "line " << index;
    EXPECT_EQ(line.days(), DayRange::create(DayIdx{day}, DayIdx{day + 1}).value())
        << "line " << index;
    EXPECT_EQ(line.amount(), usd_money(minor_units)) << "line " << index;
}

std::string context_of(const Status& status) { return status.context().value_or(std::string{}); }

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

// ---- The day: under, at and over the limit
// ---------------------------------------------------------

TEST(DayOvertime, ADayUnderTheLimitHasNoOvertime) {
    // One slot [480, 900): 900 - 480 = 420 minutes worked. The regular day is 480, and
    // 420 < 480, so overtime = max(0, 420 - 480) = 0.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 900}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 420, 480, 0);
}

TEST(DayOvertime, ADayExactlyAtTheLimitHasNoOvertime) {
    // [480, 960): 960 - 480 = 480 minutes, equal to the regular day: overtime = 480 - 480 = 0.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 960}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 480, 480, 0);
}

TEST(DayOvertime, OneMinuteOverTheLimitIsOneMinuteOfOvertime) {
    // [480, 961): 961 - 480 = 481 minutes; overtime = 481 - 480 = 1.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 961}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 481, 480, 1);
}

TEST(DayOvertime, NinetyMinutesOverTheLimitIsNinetyMinutesOfOvertime) {
    // [480, 1050): 1050 - 480 = 570 minutes; overtime = 570 - 480 = 90.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 1050}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 570, 480, 90);
}

// ---- The day: which days are listed and how they are measured
// ----------------------------------------

TEST(DayOvertime, AScheduleWithNoSlotHasNoDays) {
    const Schedule schedule = make_schedule(2, {});
    EXPECT_TRUE(days_of(schedule, weekday_calendar()).empty());
}

TEST(DayOvertime, ListsOnlyTheDaysThatHaveASlotInDayOrder) {
    // Days 0, 2 and 3 have a slot; day 1 does not. Worked minutes:
    //   day 0: [480, 900) = 420;  day 2: [480, 1010) = 530;  day 3: [600, 960) = 360.
    // Overtime against 480: 0, 530 - 480 = 50, 0.
    const Schedule schedule =
        make_schedule(3, {{3, 2, 600, 960}, {0, 0, 480, 900}, {2, 1, 480, 1010}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 3U);
    expect_day(days[0], 0, 420, 480, 0);
    expect_day(days[1], 2, 530, 480, 50);
    expect_day(days[2], 3, 360, 480, 0);
}

TEST(DayOvertime, TheDayRunsFromTheFirstStartToTheLastEndGapsIncluded) {
    // Slots [480, 600) and [720, 1010) with a gap [600, 720) between them. Minutes inside slots are
    // 120 + 290 = 410, but the day runs from 480 to 1010 = 530 minutes; overtime = 530 - 480 = 50.
    const Schedule schedule = make_schedule(2, {{0, 0, 480, 600}, {0, 1, 720, 1010}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 530, 480, 50);
}

TEST(DayOvertime, TheOrderOfTheSlotsDoesNotChangeTheDay) {
    // The same two slots as above, listed latest first: first start 480, last end 1010 either way.
    const Schedule schedule = make_schedule(2, {{0, 1, 720, 1010}, {0, 0, 480, 600}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 530, 480, 50);
}

// ---- The day: the calendar's limits
// ---------------------------------------------------------------------

TEST(DayOvertime, TheMealBreakIsPartOfTheRegularDay) {
    // A one-hour meal that starts at 12:00 (720): it fits inside [480, 960), so the calendar takes
    // it and the capacity is 480 - 60 = 420. The day runs through the meal, so the regular day is
    // the capacity plus the meal: 420 + 60 = 480. A day [480, 960) is 480 long: no overtime
    // (without the add-back it would show 480 - 420 = 60 minutes of overtime on a perfectly regular
    // day). A day [480, 1050) is 570 long: overtime = 570 - 480 = 90.
    ProductionCalendar::Spec spec = weekday_calendar();
    spec.meal_breaks.push_back({720, 720, 60});
    const Schedule regular = make_schedule(1, {{0, 0, 480, 960}});
    const Schedule long_day = make_schedule(1, {{0, 0, 480, 1050}});
    expect_day(days_of(regular, spec).at(0), 0, 480, 480, 0);
    expect_day(days_of(long_day, spec).at(0), 0, 570, 480, 90);
}

TEST(DayOvertime, TheDailyCapShortensTheRegularDay) {
    // A cap of 360 minutes: the capacity is min(480, 360) = 360, so the regular day is 360.
    //   [480, 840)  = 360 minutes: at the limit, overtime 0.
    //   [480, 960)  = 480 minutes: overtime = 480 - 360 = 120.
    ProductionCalendar::Spec spec = weekday_calendar();
    spec.max_daily_working_minutes = 360;
    expect_day(days_of(make_schedule(1, {{0, 0, 480, 840}}), spec).at(0), 0, 360, 360, 0);
    expect_day(days_of(make_schedule(1, {{0, 0, 480, 960}}), spec).at(0), 0, 480, 360, 120);
}

TEST(DayOvertime, ADayMayReachTheOvertimeLimitExactly) {
    // Regular day 480 plus 120 overtime allowed = 600. [480, 1080) = 600 minutes: allowed, with
    // overtime = 600 - 480 = 120, which is the whole allowance.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 1080}});
    const std::vector<DayOvertime> days = days_of(schedule, weekday_calendar());
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 600, 480, 120);
}

TEST(DayOvertime, RefusesADayOneMinuteBeyondTheOvertimeLimit) {
    // [480, 1081) = 601 minutes > 480 + 120 = 600. A hard limit is not priced: ConstraintViolation.
    const Schedule schedule = make_schedule(1, {{0, 0, 480, 1081}});
    const ProductionCalendar calendar = ProductionCalendar::create(weekday_calendar()).value();
    const Result<std::vector<DayOvertime>> result =
        cuecut::engine::compute_day_overtime(schedule, calendar);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(context_of(result.status()), "day=0")) << result.status().to_string();
}

TEST(DayOvertime, TheOvertimeLimitFollowsTheDailyCap) {
    // With the cap of 360 the regular day is 360 and the limit is 360 + 120 = 480.
    //   [480, 960)  = 480 minutes: allowed (overtime 120).
    //   [480, 961)  = 481 minutes: one beyond, ConstraintViolation.
    ProductionCalendar::Spec spec = weekday_calendar();
    spec.max_daily_working_minutes = 360;
    const ProductionCalendar calendar = ProductionCalendar::create(spec).value();
    EXPECT_TRUE(
        cuecut::engine::compute_day_overtime(make_schedule(1, {{0, 0, 480, 960}}), calendar).ok());
    const Result<std::vector<DayOvertime>> beyond =
        cuecut::engine::compute_day_overtime(make_schedule(1, {{0, 0, 480, 961}}), calendar);
    ASSERT_FALSE(beyond.ok());
    EXPECT_EQ(beyond.status().code(), StatusCode::ConstraintViolation);
}

TEST(DayOvertime, AShootingDayTheCalendarDoesNotWorkIsAViolationNotOvertime) {
    // Day 5 is a Saturday and the calendar lists no hours for it: there is no regular day to
    // measure against. A 60 minute slot is well inside the 120 minute allowance, so a naive
    // "all of it is overtime" would price it; it is refused instead.
    const Schedule schedule = make_schedule(1, {{5, 0, 480, 540}});
    const ProductionCalendar calendar = ProductionCalendar::create(weekday_calendar()).value();
    const Result<std::vector<DayOvertime>> result =
        cuecut::engine::compute_day_overtime(schedule, calendar);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(context_of(result.status()), "day=5")) << result.status().to_string();
}

TEST(DayOvertime, CountsEveryBreakingDayAndNamesTheFirst) {
    // Days 1 and 3 are 601 minutes long ([480, 1081)), day 2 is regular. Two days break a limit;
    // the first is day 1.
    const Schedule schedule =
        make_schedule(3, {{3, 2, 480, 1081}, {1, 0, 480, 1081}, {2, 1, 480, 900}});
    const ProductionCalendar calendar = ProductionCalendar::create(weekday_calendar()).value();
    const Result<std::vector<DayOvertime>> result =
        cuecut::engine::compute_day_overtime(schedule, calendar);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::ConstraintViolation);
    EXPECT_TRUE(contains(result.status().message(), "2")) << result.status().to_string();
    EXPECT_TRUE(contains(context_of(result.status()), "day=1")) << result.status().to_string();
}

TEST(DayOvertime, TheLongestDayIsTwentyFourHours) {
    // Hours [0, 1440) on weekdays, a cap of 1380 and 60 minutes of overtime allowed: the regular
    // day is min(1440, 1380) = 1380 and the limit is 1380 + 60 = 1440, a whole day. The slot [0,
    // 1440) is 1440 minutes: allowed, overtime = 1440 - 1380 = 60.
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    spec.weekly_hours.push_back(WeekdayHours{Weekday::Monday, interval(0, 1440)});
    spec.max_daily_working_minutes = 1380;
    spec.overtime_limit_minutes = 60;
    const Schedule schedule = make_schedule(1, {{0, 0, 0, 1440}});
    const std::vector<DayOvertime> days = days_of(schedule, spec);
    ASSERT_EQ(days.size(), 1U);
    expect_day(days[0], 0, 1440, 1380, 60);
}

TEST(DayOvertime, ACalendarWithNoOvertimeAllowanceRefusesAnyMinuteOver) {
    // overtime_limit_minutes 0: the limit is the regular day, 480. [480, 960) = 480 is allowed;
    // [480, 961) = 481 is one minute beyond the limit.
    ProductionCalendar::Spec spec = weekday_calendar();
    spec.overtime_limit_minutes = 0;
    const ProductionCalendar calendar = ProductionCalendar::create(spec).value();
    EXPECT_TRUE(
        cuecut::engine::compute_day_overtime(make_schedule(1, {{0, 0, 480, 960}}), calendar).ok());
    const Result<std::vector<DayOvertime>> beyond =
        cuecut::engine::compute_day_overtime(make_schedule(1, {{0, 0, 480, 961}}), calendar);
    ASSERT_FALSE(beyond.ok());
    EXPECT_EQ(beyond.status().code(), StatusCode::ConstraintViolation);
}

// ---- Creating the costing
// -------------------------------------------------------------------------------

TEST(OvertimeCosting, AcceptsNoTerms) { EXPECT_TRUE(OvertimeCosting::create(usd(), {}).ok()); }

TEST(OvertimeCosting, AcceptsAMultiplierOfExactlyOneHundredPercent) {
    EXPECT_TRUE(OvertimeCosting::create(usd(), {terms(kAnn, 6000, 100)}).ok());
}

TEST(OvertimeCosting, RejectsAMultiplierBelowOneHundredPercent) {
    const Result<OvertimeCosting> made = OvertimeCosting::create(usd(), {terms(kAnn, 6000, 99)});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, RejectsANegativeRate) {
    const Result<OvertimeCosting> made = OvertimeCosting::create(usd(), {terms(kAnn, -1, 150)});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, AcceptsARateOfZero) {
    EXPECT_TRUE(OvertimeCosting::create(usd(), {terms(kAnn, 0, 150)}).ok());
}

TEST(OvertimeCosting, RejectsARateInAnotherCurrency) {
    const ActorOvertimeTerms in_euros{ActorIdx{kAnn}, Money{6000, eur()}, 150};
    const Result<OvertimeCosting> made = OvertimeCosting::create(usd(), {in_euros});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, RejectsAnInvalidActorIndex) {
    const ActorOvertimeTerms nobody{ActorIdx{}, usd_money(6000), 150};
    const Result<OvertimeCosting> made = OvertimeCosting::create(usd(), {nobody});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, RejectsTwoTermsForOneActor) {
    const Result<OvertimeCosting> made =
        OvertimeCosting::create(usd(), {ann(), bob(), terms(kAnn, 5000, 125)});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::AlreadyExists);
}

// ---- Pricing: under, at and over the limit
// ----------------------------------------------------------------

TEST(OvertimeCosting, ADayUnderTheLimitCostsNothing) {
    // ANN works [480, 900) = 420 minutes, under the 480: no overtime, so no entry, no line, total
    // 0. The day is still listed, with its 0.
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{0, 0, 480, 900}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 420, 480, 0);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_TRUE(plan.breakdown.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, ADayExactlyAtTheLimitCostsNothing) {
    // ANN works [480, 960) = 480 minutes, exactly the regular day: overtime = 480 - 480 = 0.
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{0, 0, 480, 960}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 480, 480, 0);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_TRUE(plan.breakdown.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, OneMinuteOverCostsOneMinuteAtTheMultiplier) {
    // ANN works [480, 961) = 481 minutes: overtime = 481 - 480 = 1 minute.
    // 6000 * 1 * 150 / 6000 = 900000 / 6000 = 150 (a minute at 100 is 6000 / 60 = 100; times 1.5).
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann()}), make_schedule(1, {{0, 0, 480, 961}}), instance);
    ASSERT_EQ(plan.actors.size(), 1U);
    EXPECT_EQ(plan.actors[0].overtime_minutes, 1);
    EXPECT_EQ(plan.actors[0].amount, usd_money(150));
    EXPECT_EQ(plan.total, usd_money(150));
}

TEST(OvertimeCosting, NinetyMinutesOverCostsTheRateTimesTheMultiplier) {
    // ANN works [480, 1050) = 570 minutes: overtime = 570 - 480 = 90 minutes.
    // 6000 * 90 * 150 / 6000: 6000 * 90 = 540000; 540000 * 150 = 81000000; 81000000 / 6000 = 13500.
    // (Check: 100 a minute * 90 = 9000; at time and a half, 9000 * 1.5 = 13500.)
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{0, 0, 480, 1050}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 570, 480, 90);
    ASSERT_EQ(plan.actors.size(), 1U);
    EXPECT_EQ(plan.actors[0].day, DayIdx{0});
    EXPECT_EQ(plan.actors[0].actor, ActorIdx{kAnn});
    EXPECT_EQ(plan.actors[0].on_call_minutes, 570);
    EXPECT_EQ(plan.actors[0].overtime_minutes, 90);
    EXPECT_EQ(plan.actors[0].amount, usd_money(13500));
    EXPECT_EQ(plan.total, usd_money(13500));
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    expect_line(plan.breakdown, 0, "ANN", 0, 13500);
    EXPECT_FALSE(plan.breakdown.lines()[0].note().empty());
    EXPECT_EQ(breakdown_total(plan), 13500);
}

// ---- Pricing: more than one actor
// ---------------------------------------------------------------------------

TEST(OvertimeCosting, ADayWithTwoActorsPricesEachByTheirOwnRule) {
    // Day 1: S0 has ANN and BOB and runs [480, 1050): 570 - 480 = 90 minutes of overtime, and both
    // are on call all of it.
    //   ANN, 6000 an hour at 150: 6000 * 90 * 150 / 6000 = 13500.
    //   BOB, 3600 an hour at 200: 3600 * 90 = 324000; 324000 * 200 = 64800000; / 6000 = 10800.
    //   (Check: BOB is 60 a minute, 90 * 60 = 5400, doubled = 10800.)
    // Total 13500 + 10800 = 24300. Entries and lines are in actor order: ANN, then BOB.
    const ProblemInstance instance = make_instance({{kAnn, kBob}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{1, 0, 480, 1050}}), instance);
    ASSERT_EQ(plan.actors.size(), 2U);
    EXPECT_EQ(plan.actors[0].actor, ActorIdx{kAnn});
    EXPECT_EQ(plan.actors[0].amount, usd_money(13500));
    EXPECT_EQ(plan.actors[1].actor, ActorIdx{kBob});
    EXPECT_EQ(plan.actors[1].amount, usd_money(10800));
    EXPECT_EQ(plan.total, usd_money(24300));
    ASSERT_EQ(plan.breakdown.lines().size(), 2U);
    expect_line(plan.breakdown, 0, "ANN", 1, 13500);
    expect_line(plan.breakdown, 1, "BOB", 1, 10800);
    EXPECT_EQ(breakdown_total(plan), 24300);
}

TEST(OvertimeCosting, AnActorIsChargedOnlyForTheirOwnHoursBeyondTheDay) {
    // Day 0: S0 (ANN and BOB) [480, 780) and S1 (ANN) [780, 1050). The day runs 480 to 1050 = 570,
    // overtime 90. ANN is on call from 480 to 1050 = 570: 90 minutes over, 6000 * 90 * 150 / 6000 =
    // 13500. BOB is on call from 480 to 780 = 300 < 480: no overtime, no entry, no line.
    const ProblemInstance instance = make_instance({{kAnn, kBob}, {kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}),
                make_schedule(2, {{0, 0, 480, 780}, {0, 1, 780, 1050}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 570, 480, 90);
    ASSERT_EQ(plan.actors.size(), 1U);
    EXPECT_EQ(plan.actors[0].actor, ActorIdx{kAnn});
    EXPECT_EQ(plan.actors[0].on_call_minutes, 570);
    EXPECT_EQ(plan.total, usd_money(13500));
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    expect_line(plan.breakdown, 0, "ANN", 0, 13500);
}

TEST(OvertimeCosting, ADayCanRunOverWithoutAnyActorBeingOverTheLimit) {
    // Day 0: S0 (ANN) [480, 780) = 300 and S1 (BOB) [780, 1050) = 270. The company day is
    // 1050 - 480 = 570, 90 over. ANN is on call 300 and BOB 270, both under 480: nobody is paid.
    const ProblemInstance instance = make_instance({{kAnn}, {kBob}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}),
                make_schedule(2, {{0, 0, 480, 780}, {0, 1, 780, 1050}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 570, 480, 90);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, ADayWithNoActorsHasOvertimeMinutesButNoCost) {
    // S0 has no actor and runs [480, 1050): the day is 90 over, but nobody is charged.
    const ProblemInstance instance = make_instance({{}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{0, 0, 480, 1050}}), instance);
    ASSERT_EQ(plan.days.size(), 1U);
    expect_day(plan.days[0], 0, 570, 480, 90);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, PricesEachDayOnItsOwn) {
    // ANN on day 0 [480, 1050): 570 - 480 = 90 over: 6000 * 90 * 150 / 6000 = 13500.
    // ANN on day 2 [480, 990):  510 - 480 = 30 over: 6000 * 30 = 180000; * 150 = 27000000;
    //   / 6000 = 4500. Day 1 has no slot and is not listed.
    // Total 13500 + 4500 = 18000, lines by day.
    const ProblemInstance instance = make_instance({{kAnn}, {kAnn}});
    const OvertimePlan plan = plan_of(
        costing_for({ann()}), make_schedule(2, {{2, 1, 480, 990}, {0, 0, 480, 1050}}), instance);
    ASSERT_EQ(plan.days.size(), 2U);
    expect_day(plan.days[0], 0, 570, 480, 90);
    expect_day(plan.days[1], 2, 510, 480, 30);
    ASSERT_EQ(plan.breakdown.lines().size(), 2U);
    expect_line(plan.breakdown, 0, "ANN", 0, 13500);
    expect_line(plan.breakdown, 1, "ANN", 2, 4500);
    EXPECT_EQ(plan.total, usd_money(18000));
}

// ---- Pricing: the rules of the money
// ------------------------------------------------------------------------

TEST(OvertimeCosting, AMultiplierOfOneHundredPercentPaysStraightTime) {
    // 90 minutes at 6000 an hour and 100 percent: 6000 * 90 * 100 / 6000 = 54000000 / 6000 = 9000
    // (100 a minute * 90).
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan = plan_of(costing_for({terms(kAnn, 6000, 100)}),
                                      make_schedule(1, {{0, 0, 480, 1050}}), instance);
    EXPECT_EQ(plan.total, usd_money(9000));
}

TEST(OvertimeCosting, ARateOfZeroKeepsAZeroLine) {
    // A rate of 0 pays nothing: 0 * 90 * 150 / 6000 = 0. The overtime is still visible.
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan = plan_of(costing_for({terms(kAnn, 0, 150)}),
                                      make_schedule(1, {{0, 0, 480, 1050}}), instance);
    ASSERT_EQ(plan.actors.size(), 1U);
    EXPECT_EQ(plan.actors[0].overtime_minutes, 90);
    EXPECT_EQ(plan.actors[0].amount, usd_money(0));
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    expect_line(plan.breakdown, 0, "ANN", 0, 0);
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, RoundsHalfUpOnceForEachActorDay) {
    // Rate 1001, 150 percent, 20 minutes over ([480, 980) is 500 long): 1001 * 20 * 150 / 6000 =
    // 3003000 / 6000 = 500.5, an exact tie, so it rounds up to 501 (the figure in
    // docs/specs/payment-rules.md for the hourly overtime rule). Two such days are rounded one by
    // one: 501 + 501 = 1002, not the rounded sum of 1001.0, which would be 1001.
    const ProblemInstance instance = make_instance({{kAnn}, {kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({terms(kAnn, 1001, 150)}),
                make_schedule(2, {{0, 0, 480, 980}, {1, 1, 480, 980}}), instance);
    ASSERT_EQ(plan.actors.size(), 2U);
    EXPECT_EQ(plan.actors[0].amount, usd_money(501));
    EXPECT_EQ(plan.actors[1].amount, usd_money(501));
    EXPECT_EQ(plan.total, usd_money(1002));
}

TEST(OvertimeCosting, OvertimeAtTheLongestDayIsPricedInFull) {
    // The 24-hour calendar: regular day 1380, the slot [0, 1440) is 1440 long, so 60 minutes over.
    // 6000 * 60 * 150 / 6000: 6000 * 60 = 360000; * 150 = 54000000; / 6000 = 9000.
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    spec.weekly_hours.push_back(WeekdayHours{Weekday::Monday, interval(0, 1440)});
    spec.max_daily_working_minutes = 1380;
    spec.overtime_limit_minutes = 60;
    const ProblemInstance instance = make_instance({{kAnn}}, spec);
    const OvertimePlan plan =
        plan_of(costing_for({ann()}), make_schedule(1, {{0, 0, 0, 1440}}), instance);
    ASSERT_EQ(plan.actors.size(), 1U);
    EXPECT_EQ(plan.actors[0].overtime_minutes, 60);
    EXPECT_EQ(plan.total, usd_money(9000));
}

TEST(OvertimeCosting, RefusesARateWhoseProductWithTheMinutesDoesNotFit) {
    // Rate int64 max, 90 minutes over: the product 9223372036854775807 * 90 does not fit.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan = costing_for({terms(kAnn, kMax, 150)})
                                          .price(make_schedule(1, {{0, 0, 480, 1050}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, RefusesAProductWithTheMultiplierThatDoesNotFit) {
    // Rate 10^17, one minute over: 10^17 * 1 = 10^17 fits (the limit is about 9.22 * 10^18), but
    // 10^17 * 150 = 1.5 * 10^19 does not.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan = costing_for({terms(kAnn, 100000000000000000, 150)})
                                          .price(make_schedule(1, {{0, 0, 480, 961}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::InvalidArgument);
}

// ---- Pricing: terms and schedules that do not fit
// -------------------------------------------------------------

TEST(OvertimeCosting, AnActorInOvertimeWithNoTermsIsNotFoundNeverFree) {
    // Only BOB has terms. ANN is 90 over on days 0 and 1: two actor-days that cannot be priced.
    // The message counts them and the context names the first, ANN on day 0.
    const ProblemInstance instance = make_instance({{kAnn}, {kAnn}});
    const Result<OvertimePlan> plan = costing_for({bob()}).price(
        make_schedule(2, {{1, 1, 480, 1050}, {0, 0, 480, 1050}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(plan.status().message(), "2")) << plan.status().to_string();
    EXPECT_TRUE(contains(context_of(plan.status()), "ANN")) << plan.status().to_string();
    EXPECT_TRUE(contains(context_of(plan.status()), "day=0")) << plan.status().to_string();
}

TEST(OvertimeCosting, AnActorUnderTheLimitNeedsNoTerms) {
    // ANN is under the limit, so having no terms costs nothing and is not an error.
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({bob()}), make_schedule(1, {{0, 0, 480, 900}}), instance);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, NoTermsAtAllIsFineWhenNobodyIsInOvertime) {
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({}), make_schedule(1, {{0, 0, 480, 960}}), instance);
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, ATermForAnActorTheInstanceDoesNotHaveIsNotFound) {
    // The instance has actors 0 and 1; the terms are for actor 5. Refused even though nobody is in
    // overtime.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan =
        costing_for({terms(5, 6000, 150)}).price(make_schedule(1, {{0, 0, 480, 900}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(context_of(plan.status()), "5")) << plan.status().to_string();
}

TEST(OvertimeCosting, ADayBeyondTheCalendarsLimitIsNotPriced) {
    // [480, 1081) is 601 minutes, one beyond 480 + 120. The terms are fine, but a hard limit is not
    // turned into money.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan =
        costing_for({ann()}).price(make_schedule(1, {{0, 0, 480, 1081}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::ConstraintViolation);
}

TEST(OvertimeCosting, AShootingDayTheCalendarDoesNotWorkIsNotPriced) {
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan =
        costing_for({ann()}).price(make_schedule(1, {{5, 0, 480, 540}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::ConstraintViolation);
}

TEST(OvertimeCosting, RefusesAScheduleWithAnotherNumberOfScenes) {
    // The instance has 1 scene, the schedule has room for 2.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan =
        costing_for({ann()}).price(make_schedule(2, {{0, 0, 480, 900}}), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, RefusesAScheduleWithAnotherNumberOfDays) {
    // The instance has 8 days, the schedule has 7.
    const ProblemInstance instance = make_instance({{kAnn}});
    const Result<OvertimePlan> plan =
        costing_for({ann()}).price(make_schedule(1, {{0, 0, 480, 900}}, kDays - 1), instance);
    ASSERT_FALSE(plan.ok());
    EXPECT_EQ(plan.status().code(), StatusCode::InvalidArgument);
}

TEST(OvertimeCosting, AnEmptyScheduleHasNoOvertime) {
    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan = plan_of(costing_for({ann()}), make_schedule(1, {}), instance);
    EXPECT_TRUE(plan.days.empty());
    EXPECT_TRUE(plan.actors.empty());
    EXPECT_TRUE(plan.breakdown.empty());
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(OvertimeCosting, PricesTheSameScheduleTheSameWayEveryTime) {
    const ProblemInstance instance = make_instance({{kAnn, kBob}, {kAnn}});
    const Schedule schedule = make_schedule(2, {{0, 0, 480, 1050}, {2, 1, 480, 990}});
    const OvertimeCosting costing = costing_for({bob(), ann()});
    const OvertimePlan first = plan_of(costing, schedule, instance);
    const OvertimePlan second = plan_of(costing, schedule, instance);
    EXPECT_EQ(first.breakdown.lines(), second.breakdown.lines());
    EXPECT_EQ(first.total, second.total);
    EXPECT_EQ(first.actors.size(), second.actors.size());
    // Day 0: ANN 13500 and BOB 10800. Day 2: ANN 30 over, 4500. Total 13500 + 10800 + 4500 = 28800.
    EXPECT_EQ(first.total, usd_money(28800));
}

// ---- Overtime is money, counted once
// ------------------------------------------------------------------------

TEST(OvertimeCosting, TheBreakdownCarriesOnlyOvertimeLines) {
    // Pay for the regular day is the working-day rule's. This breakdown has the OVERTIME component
    // and nothing else, and no penalty: a CostBreakdown holds only money.
    const ProblemInstance instance = make_instance({{kAnn, kBob}});
    const OvertimePlan plan =
        plan_of(costing_for({ann(), bob()}), make_schedule(1, {{0, 0, 480, 1050}}), instance);
    const Result<std::vector<cuecut::engine::ComponentTotal>> totals =
        plan.breakdown.component_totals();
    ASSERT_TRUE(totals.ok());
    ASSERT_EQ(totals.value().size(), 1U);
    EXPECT_EQ(totals.value()[0].component, CostComponent::Overtime);
    EXPECT_EQ(totals.value()[0].amount, usd_money(24300));  // 13500 + 10800
}

TEST(OvertimeCosting, OvertimeIsPartOfTheActorsMonetaryCostAndIsCountedOnce) {
    // ANN is paid a flat day of 50000 (it covers the regular day whatever the hours) and is 90
    // minutes over: 13500 of overtime. Her cost for the day is 50000 + 13500 = 63500, with the
    // overtime in the total once: the flat rule has no overtime line of its own.
    PaymentRuleRegistry registry;
    ASSERT_TRUE(cuecut::engine::register_actor_payment_rules(registry).ok());
    const PaymentConfigResult config = registry.load_config(
        nlohmann::json::parse(R"({"type": "flat_daily", "currency": "USD", "day_rate": 50000})"));
    ASSERT_TRUE(config.ok()) << config.error().message;
    const ActorWork work{"ANN", {DayIdx{0}}, {}, {}};
    const Result<CostBreakdown> working = registry.cost(config.value(), work);
    ASSERT_TRUE(working.ok()) << working.status().to_string();

    const ProblemInstance instance = make_instance({{kAnn}});
    const OvertimePlan plan =
        plan_of(costing_for({ann()}), make_schedule(1, {{0, 0, 480, 1050}}), instance);
    const Result<CostBreakdown> combined = cuecut::engine::add(working.value(), plan.breakdown);
    ASSERT_TRUE(combined.ok()) << combined.status().to_string();

    EXPECT_EQ(combined.value().total().value(), usd_money(63500));
    EXPECT_EQ(combined.value().total_for(CostComponent::ActorWorking).value(), usd_money(50000));
    EXPECT_EQ(combined.value().total_for(CostComponent::Overtime).value(), usd_money(13500));
    EXPECT_EQ(combined.value().total_for_resource("ANN").value(), usd_money(63500));
}
