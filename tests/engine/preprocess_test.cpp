#include "cuecut/engine/preprocess.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using cuecut::engine::Actor;
using cuecut::engine::ActorIdx;
using cuecut::engine::CompiledLocks;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DaylightPeriod;
using cuecut::engine::DaylightWindow;
using cuecut::engine::DayRange;
using cuecut::engine::DynamicBitset;
using cuecut::engine::Interval;
using cuecut::engine::Location;
using cuecut::engine::LocationIdx;
using cuecut::engine::make_interval;
using cuecut::engine::Money;
using cuecut::engine::PermitRules;
using cuecut::engine::preprocess;
using cuecut::engine::Preprocessed;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::ScenePin;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;
using cuecut::engine::Weekday;
using cuecut::engine::WeekdayHours;

namespace {

constexpr int kDays = 14;

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }

Interval minutes(int start, int end) { return make_interval(start, end, "test", false).value(); }

// Day 0 is a Monday and Monday to Friday are worked 09:00-17:00. With a horizon of 14 days the
// working days are 0 1 2 3 4 and 7 8 9 10 11; days 5 6 12 13 are weekends.
ProductionCalendar calendar(std::vector<DaylightPeriod> daylight = {}) {
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        spec.weekly_hours.push_back(WeekdayHours{weekday, minutes(540, 1020)});
    }
    spec.daylight_periods = std::move(daylight);
    return ProductionCalendar::create(std::move(spec)).value();
}

// Sunrise and sunset used by the daylight tests:
//   days 0..6   sunrise 07:00 (420), sunset 17:00 (1020): 600 minutes of light
//   days 7..13  sunrise 06:00 (360), sunset 19:00 (1140): 780 minutes of light
std::vector<DaylightPeriod> two_seasons() {
    return {DaylightPeriod{days(0, 7), minutes(420, 1020)},
            DaylightPeriod{days(7, 14), minutes(360, 1140)}};
}

Actor actor(std::string id, std::optional<int> contract_start = std::nullopt,
            std::optional<int> contract_stop = std::nullopt,
            std::vector<DayRange> availability = {days(0, kDays)}) {
    Actor::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = std::move(availability);
    if (contract_start) {
        spec.contract_start = DayIdx{*contract_start};
    }
    if (contract_stop) {
        spec.contract_stop = DayIdx{*contract_stop};
    }
    return Actor::create(std::move(spec)).value();
}

Location location(std::string id, std::vector<DayRange> availability = {days(0, kDays)},
                  PermitRules permit = {}, std::optional<DaylightWindow> daylight = std::nullopt) {
    Location::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = std::move(availability);
    spec.permit = std::move(permit);
    spec.daylight = daylight;
    return Location::create(std::move(spec)).value();
}

Scene scene(std::string id, int loc = 0, std::vector<int> actors = {}, int duration = 60) {
    Scene result;
    result.external_id = std::move(id);
    result.location = LocationIdx{loc};
    for (const int index : actors) {
        result.actors.emplace_back(index);
    }
    result.duration_minutes = duration;
    return result;
}

// Everything a test varies. By default: two actors always available and under no contract limit,
// one location always available, the Monday to Friday calendar without daylight data.
struct World {
    std::vector<Scene> scenes;
    std::vector<Actor> actors = {actor("A-1"), actor("A-2")};
    std::vector<Location> locations = {location("L-1")};
    ProductionCalendar cal = calendar();
};

ProblemInstance build(World world) {
    return ProblemInstance::create(
               ProblemInstance::Spec{std::move(world.scenes), std::move(world.actors),
                                     std::move(world.locations), std::move(world.cal), kDays})
        .value();
}

// A matrix over `count` locations with no leg stated.
TravelMatrix no_travel(std::int32_t count) {
    return TravelMatrix::create(count, Currency::create("USD").value()).value();
}

Result<Preprocessed> run(World world, CompiledLocks locks = {}) {
    const auto location_count = static_cast<std::int32_t>(world.locations.size());
    const ProblemInstance problem = build(std::move(world));
    return preprocess(problem, no_travel(location_count), locks);
}

std::vector<int> set_days(const DynamicBitset& bits) {
    std::vector<int> result;
    bits.for_each_set_bit([&result](std::size_t day) { result.push_back(static_cast<int>(day)); });
    return result;
}

using Days = std::vector<int>;

const Days kWorking = {0, 1, 2, 3, 4, 7, 8, 9, 10, 11};

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// The run must be Infeasible and its context must contain every one of `parts`.
void expect_infeasible(Result<Preprocessed> result, const std::vector<std::string>& parts) {
    ASSERT_FALSE(result.ok());
    const Status& status = result.status();
    EXPECT_EQ(status.code(), StatusCode::Infeasible) << status.to_string();
    const std::string context = status.context().value_or("");
    for (const std::string& part : parts) {
        EXPECT_TRUE(contains(context, part)) << "missing '" << part << "' in: " << context;
    }
}

ScenePin pin(int scene_index, int day, std::string tag) {
    ScenePin result;
    result.scene = SceneIdx{scene_index};
    result.day = DayIdx{day};
    result.day_tag = std::move(tag);
    return result;
}

CompiledLocks locked(std::vector<ScenePin> pins) {
    CompiledLocks result;
    for (const ScenePin& each : pins) {
        result.locked_scenes.push_back(each.scene);
    }
    result.fixed = std::move(pins);
    return result;
}

}  // namespace

// ---- Order --------------------------------------------------------------------------------

TEST(Preprocess, OrdersScenesDependenciesFirstSmallestSceneFirst) {
    // S-3 needs S-1 and S-1 needs S-2, so the edges (dependency -> scene) are 2 -> 1 and 1 -> 3.
    // Kahn with the smallest ready scene first:
    //   ready {0, 2}  pick 0
    //   ready {2}     pick 2   (1 waits for 2)
    //   ready {1}     pick 1
    //   ready {3}     pick 3
    // so the order is 0 2 1 3, not the index order 0 1 2 3.
    World world;
    world.scenes = {scene("S-0"), scene("S-1"), scene("S-2"), scene("S-3")};
    world.scenes[3].dependencies = {SceneIdx{1}};
    world.scenes[1].dependencies = {SceneIdx{2}};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    const std::vector<SceneIdx> expected = {SceneIdx{0}, SceneIdx{2}, SceneIdx{1}, SceneIdx{3}};
    EXPECT_EQ(result.value().order(), expected);
}

TEST(Preprocess, KeepsIndexOrderWithoutDependencies) {
    World world;
    world.scenes = {scene("S-0"), scene("S-1"), scene("S-2")};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    const std::vector<SceneIdx> expected = {SceneIdx{0}, SceneIdx{1}, SceneIdx{2}};
    EXPECT_EQ(result.value().order(), expected);
}

// ---- One narrowing factor at a time -----------------------------------------------------------

TEST(Preprocess, DomainAloneKeepsWeekendsButSchedulableDaysDoNot) {
    // No restriction anywhere: the domain is all 14 days (ProblemInstance applies no calendar),
    // the schedulable days are the working days only: 0-4 and 7-11.
    World world;
    world.scenes = {scene("S-0")};
    const ProblemInstance problem = build(std::move(world));
    ASSERT_EQ(problem.domain(SceneIdx{0}).count(), 14U);
    const Result<Preprocessed> result = preprocess(problem, no_travel(1), CompiledLocks{});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
}

TEST(Preprocess, CarriesSceneDateRestrictionsThroughTheDomain) {
    // S-0 prohibited [0,2): domain 2..13; with the working days: 2 3 4 7 8 9 10 11.
    // S-1 permitted [3,9): domain 3..8; with the working days: 3 4 7 8 (5 and 6 are a weekend).
    World world;
    world.scenes = {scene("S-0"), scene("S-1")};
    world.scenes[0].date_restrictions.prohibited = {days(0, 2)};
    world.scenes[1].date_restrictions.permitted = {days(3, 9)};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})),
              (Days{2, 3, 4, 7, 8, 9, 10, 11}));
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), (Days{3, 4, 7, 8}));
}

TEST(Preprocess, CarriesActorAvailabilityThroughTheDomain) {
    // A-1 is available on [0,8) = 0..7. With the working days: 0 1 2 3 4 7.
    World world;
    world.actors = {actor("A-1", std::nullopt, std::nullopt, {days(0, 8)})};
    world.scenes = {scene("S-0", 0, {0})};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{0, 1, 2, 3, 4, 7}));
}

TEST(Preprocess, AppliesWorkingDaysOfTheCalendar) {
    // An exceptional Saturday: day 5 is worked, so it joins the working days.
    ProductionCalendar::Spec spec;
    spec.day_zero_weekday = Weekday::Monday;
    spec.weekly_hours.push_back(WeekdayHours{Weekday::Monday, minutes(540, 1020)});
    spec.exceptional_working_days.push_back({DayIdx{5}, minutes(540, 1020)});
    // Monday is worked on days 0 and 7; day 5 is an exception; nothing else.
    World world;
    world.cal = ProductionCalendar::create(std::move(spec)).value();
    world.scenes = {scene("S-0")};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{0, 5, 7}));
}

TEST(Preprocess, AppliesActorContractWindowsInclusiveAtBothEnds) {
    // A-1 under contract on days 3..8 (start and stop both inside the contract): 3 4 5 6 7 8.
    // With the working days: 3 4 7 8. Days 2 and 9 are outside the contract even though worked.
    World world;
    world.actors = {actor("A-1", 3, 8), actor("A-2")};
    world.scenes = {scene("S-0", 0, {0})};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{3, 4, 7, 8}));
}

TEST(Preprocess, IntersectsTheContractsOfEveryActorOfTheScene) {
    // A-1 contract 3..8, A-2 contract 5..12: both 5..8; with the working days: 7 8.
    World world;
    world.actors = {actor("A-1", 3, 8), actor("A-2", 5, 12)};
    world.scenes = {scene("S-0", 0, {0, 1})};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{7, 8}));
}

TEST(Preprocess, AppliesLocationAvailability) {
    // L-1 available [1,10) = 1..9. With the working days: 1 2 3 4 7 8 9. Day 10 is out.
    World world;
    world.locations = {location("L-1", {days(1, 10)})};
    world.scenes = {scene("S-0")};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{1, 2, 3, 4, 7, 8, 9}));
}

TEST(Preprocess, AppliesPermitDatesAndAnEmptyListAllowsEveryDay) {
    // L-1 permitted on [2,5) and [8,10) = 2 3 4 8 9: all of them working days.
    // L-2 has no permit list: every day, so just the working days.
    World world;
    PermitRules permit;
    permit.permitted_dates = {days(2, 5), days(8, 10)};
    world.locations = {location("L-1", {days(0, kDays)}, permit), location("L-2")};
    world.scenes = {scene("S-0", 0), scene("S-1", 1)};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{2, 3, 4, 8, 9}));
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), kWorking);
}

TEST(Preprocess, ExcludesDaysWhereASceneCannotFitInTheDaylight) {
    // Daylight of the scene's own rule {30 after sunrise, 30 before sunset}:
    //   days 0..6   420+30 .. 1020-30 = 450..990  = 540 minutes
    //   days 7..13  360+30 .. 1140-30 = 390..1110 = 720 minutes
    // S-0 needs 540: fits days 0..6 EXACTLY (boundary) and days 7..13: the working days.
    // S-1 needs 541: one minute too long for days 0..6: 7 8 9 10 11.
    // S-2 needs 720: fits days 7..13 exactly: 7 8 9 10 11.
    World world;
    world.cal = calendar(two_seasons());
    world.scenes = {scene("S-0", 0, {}, 540), scene("S-1", 0, {}, 541), scene("S-2", 0, {}, 720)};
    for (Scene& each : world.scenes) {
        each.daylight = DaylightWindow{30, 30};
    }
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), (Days{7, 8, 9, 10, 11}));
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{2})), (Days{7, 8, 9, 10, 11}));
}

TEST(Preprocess, AppliesTheLocationsDaylightRuleToItsScenes) {
    // L-2 allows daylight minus 120 minutes before sunset, nothing after sunrise:
    //   days 0..6   420 .. 1020-120=900  = 480 minutes
    //   days 7..13  360 .. 1140-120=1020 = 660 minutes
    // S-0 at L-1 (no rule) needs 600 and has no rule of its own: unaffected, the working days.
    // S-1 at L-2 needs 480: fits days 0..6 exactly: the working days.
    // S-2 at L-2 needs 481: only days 7..13: 7 8 9 10 11.
    World world;
    world.cal = calendar(two_seasons());
    world.locations = {location("L-1"),
                       location("L-2", {days(0, kDays)}, {}, DaylightWindow{0, 120})};
    world.scenes = {scene("S-0", 0, {}, 600), scene("S-1", 1, {}, 480), scene("S-2", 1, {}, 481)};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), kWorking);
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{2})), (Days{7, 8, 9, 10, 11}));
}

TEST(Preprocess, IntersectsTheSceneAndLocationDaylightRules) {
    // Scene {60 after sunrise, 0 before sunset}, location {0, 60 before sunset}:
    //   days 0..6   start max(480, 420) = 480, end min(1020, 960) = 960: 480 minutes
    //   days 7..13  start max(420, 360) = 420, end min(1140, 1080) = 1080: 660 minutes
    // S-0 needs 480: the working days. S-1 needs 481: 7 8 9 10 11.
    World world;
    world.cal = calendar(two_seasons());
    world.locations = {location("L-1", {days(0, kDays)}, {}, DaylightWindow{0, 60})};
    world.scenes = {scene("S-0", 0, {}, 480), scene("S-1", 0, {}, 481)};
    for (Scene& each : world.scenes) {
        each.daylight = DaylightWindow{60, 0};
    }
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), (Days{7, 8, 9, 10, 11}));
}

TEST(Preprocess, DoesNotExcludeDaysWithoutDaylightData) {
    // The calendar has no sunrise or sunset, so nothing can be proved: a 1000-minute scene with a
    // daylight rule keeps every working day (a necessary-condition filter never guesses).
    World world;
    world.scenes = {scene("S-0", 0, {}, 1000)};
    world.scenes[0].daylight = DaylightWindow{30, 30};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
}

TEST(Preprocess, FixesALockedSceneToItsDay) {
    // S-1 is locked to day 3 (a working day): its schedulable days are {3}. S-0 is untouched.
    World world;
    world.scenes = {scene("S-0"), scene("S-1")};
    const Result<Preprocessed> result = run(std::move(world), locked({pin(1, 3, "L-A")}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), kWorking);
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{1})), (Days{3}));
}

TEST(Preprocess, AllFactorsTogether) {
    // One scene at L-2 with actor A-1:
    //   domain: permitted [0,12) = 0..11
    //   working days:        0 1 2 3 4 7 8 9 10 11
    //   A-1 contract 2..9:   2 3 4 7 8 9
    //   L-2 available [3,11): 3 4 7 8 9
    //   L-2 permit [4,9):     4 7 8
    //   daylight (needs 541 of {30,30}): days 0..6 give 540: only 7..13 qualify: 7 8
    // Left: 7 8.
    World world;
    world.cal = calendar(two_seasons());
    world.actors = {actor("A-1", 2, 9)};
    PermitRules permit;
    permit.permitted_dates = {days(4, 9)};
    world.locations = {location("L-1"), location("L-2", {days(3, 11)}, permit)};
    world.scenes = {scene("S-0", 1, {0}, 541)};
    world.scenes[0].date_restrictions.permitted = {days(0, 12)};
    world.scenes[0].daylight = DaylightWindow{30, 30};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{7, 8}));
}

// ---- Empty schedulable domains ----------------------------------------------------------------

TEST(Preprocess, NamesTheCalendarWhenOnlyWeekendDaysRemain) {
    // S-0 permitted [5,7) = days 5 and 6, a weekend: the domain is {5, 6}, no working day.
    World world;
    world.scenes = {scene("S-0")};
    world.scenes[0].date_restrictions.permitted = {days(5, 7)};
    expect_infeasible(run(std::move(world)), {"S-0", "calendar working days"});
}

TEST(Preprocess, NamesTheActorWhoseContractEmptiesTheDomain) {
    // S-0 permitted [0,5): working days 0..4. A-2's contract is 12..13: nothing in common.
    // A-1 (no contract limit) is not blamed.
    World world;
    world.actors = {actor("A-1"), actor("A-2", 12, 13)};
    world.scenes = {scene("S-0", 0, {0, 1})};
    world.scenes[0].date_restrictions.permitted = {days(0, 5)};
    expect_infeasible(run(std::move(world)), {"S-0", "contract window of actor A-2"});
}

TEST(Preprocess, NamesTheLocationWhoseAvailabilityEmptiesTheDomain) {
    // L-1 is available on [12,14) = days 12 and 13, both weekend days.
    World world;
    world.locations = {location("L-1", {days(12, 14)})};
    world.scenes = {scene("S-0")};
    expect_infeasible(run(std::move(world)), {"S-0", "availability of location L-1"});
}

TEST(Preprocess, NamesThePermitWhenItsDatesEmptyTheDomain) {
    // L-1 is permitted on [5,7) only: a weekend.
    World world;
    PermitRules permit;
    permit.permitted_dates = {days(5, 7)};
    world.locations = {location("L-1", {days(0, kDays)}, permit)};
    world.scenes = {scene("S-0")};
    expect_infeasible(run(std::move(world)), {"S-0", "permit dates of location L-1"});
}

TEST(Preprocess, NamesTheDaylightWindowWhenTheSceneNeverFits) {
    // The longest usable light with {30,30} is 720 minutes (days 7..13); the scene needs 721.
    World world;
    world.cal = calendar(two_seasons());
    world.scenes = {scene("S-0", 0, {}, 721)};
    world.scenes[0].daylight = DaylightWindow{30, 30};
    expect_infeasible(run(std::move(world)), {"S-0", "daylight window"});
}

TEST(Preprocess, NamesTheCalendarWhenALockedDayIsNotWorked) {
    // Day 5 is a Saturday. The pin passes the domain (no restriction) and the calendar removes it.
    World world;
    world.scenes = {scene("S-0"), scene("S-1")};
    expect_infeasible(run(std::move(world), locked({pin(1, 5, "L-A")})),
                      {"S-1", "locked day 5", "'L-A'", "calendar working days"});
}

TEST(Preprocess, NamesTheDomainWhenALockedDayIsOutsideIt) {
    // S-0 prohibits day 3, a working day; the lock fixes the scene to day 3.
    World world;
    world.scenes = {scene("S-0")};
    world.scenes[0].date_restrictions.prohibited = {days(3, 4)};
    expect_infeasible(run(std::move(world), locked({pin(0, 3, "L-A")})),
                      {"S-0", "locked day 3", "'L-A'", "not in the domain"});
}

TEST(Preprocess, NamesEverySceneWithoutASchedulableDayInSceneOrder) {
    // S-0 fine; S-1 weekend only; S-2 fine; S-3 never fits the daylight (721 > 720).
    World world;
    world.cal = calendar(two_seasons());
    world.scenes = {scene("S-0"), scene("S-1"), scene("S-2"), scene("S-3", 0, {}, 721)};
    world.scenes[1].date_restrictions.permitted = {days(5, 7)};
    world.scenes[3].daylight = DaylightWindow{30, 30};
    const Result<Preprocessed> result = run(std::move(world));
    expect_infeasible(result, {"S-1: calendar working days; S-3: daylight window"});
    EXPECT_FALSE(contains(result.status().context().value_or(""), "S-0"));
    EXPECT_FALSE(contains(result.status().context().value_or(""), "S-2"));
}

TEST(Preprocess, ReportsTheFirstFactorInTheFixedOrderWhenSeveralWouldEmptyIt) {
    // S-0 permitted [0,5): working days 0..4. A-1's contract (12..13) and L-1's availability
    // ([5,7)) would each empty it alone. The contract comes before the location in the fixed order.
    World world;
    world.actors = {actor("A-1", 12, 13)};
    world.locations = {location("L-1", {days(5, 7)})};
    world.scenes = {scene("S-0", 0, {0})};
    world.scenes[0].date_restrictions.permitted = {days(0, 5)};
    const Result<Preprocessed> result = run(std::move(world));
    expect_infeasible(result, {"S-0", "contract window of actor A-1"});
    EXPECT_FALSE(contains(result.status().context().value_or(""), "availability of location"));
}

TEST(Preprocess, KeepsASingleSurvivingDayAtTheBoundary) {
    // Permitted [4,6) = days 4 and 5; day 5 is a Saturday: exactly day 4 survives.
    World world;
    world.scenes = {scene("S-0")};
    world.scenes[0].date_restrictions.permitted = {days(4, 6)};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{0})), (Days{4}));
}

// ---- Clusters ---------------------------------------------------------------------------------

TEST(Preprocess, ClustersScenesSharingALocationOrAnActor) {
    // S-0 L-0 {A-0}   S-1 L-1 {A-1}   S-2 L-0 {}   S-3 L-2 {A-1}   S-4 L-3 {}
    // L-0 links S-0 and S-2; A-1 links S-1 and S-3; S-4 is alone.
    // Clusters numbered by their smallest scene: {0,2} = 0, {1,3} = 1, {4} = 2.
    World world;
    world.actors = {actor("A-0"), actor("A-1")};
    world.locations = {location("L-0"), location("L-1"), location("L-2"), location("L-3")};
    world.scenes = {scene("S-0", 0, {0}), scene("S-1", 1, {1}), scene("S-2", 0, {}),
                    scene("S-3", 2, {1}), scene("S-4", 3, {})};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    const Preprocessed& p = result.value();
    EXPECT_EQ(p.cluster_count(), 3);
    EXPECT_EQ(p.cluster(SceneIdx{0}), 0);
    EXPECT_EQ(p.cluster(SceneIdx{1}), 1);
    EXPECT_EQ(p.cluster(SceneIdx{2}), 0);
    EXPECT_EQ(p.cluster(SceneIdx{3}), 1);
    EXPECT_EQ(p.cluster(SceneIdx{4}), 2);
}

TEST(Preprocess, ClustersAreTransitiveAcrossLocationsAndActors) {
    // S-0 L-0 {A-0}; S-1 L-1 {A-0}; S-2 L-1 {A-1}; S-3 L-2 {A-1}; S-4 L-3 {}
    // S-0~S-1 by A-0, S-1~S-2 by L-1, S-2~S-3 by A-1: one cluster {0,1,2,3} = 0; S-4 = 1.
    World world;
    world.actors = {actor("A-0"), actor("A-1")};
    world.locations = {location("L-0"), location("L-1"), location("L-2"), location("L-3")};
    world.scenes = {scene("S-0", 0, {0}), scene("S-1", 1, {0}), scene("S-2", 1, {1}),
                    scene("S-3", 2, {1}), scene("S-4", 3, {})};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    const Preprocessed& p = result.value();
    EXPECT_EQ(p.cluster_count(), 2);
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(p.cluster(SceneIdx{i}), 0) << "scene " << i;
    }
    EXPECT_EQ(p.cluster(SceneIdx{4}), 1);
}

TEST(Preprocess, GivesEverySceneItsOwnClusterWhenNothingIsShared) {
    World world;
    world.locations = {location("L-0"), location("L-1"), location("L-2")};
    world.scenes = {scene("S-0", 0), scene("S-1", 1), scene("S-2", 2)};
    const Result<Preprocessed> result = run(std::move(world));
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().cluster_count(), 3);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(result.value().cluster(SceneIdx{i}), i);
    }
}

// ---- Travel closure ---------------------------------------------------------------------------

TEST(Preprocess, ClosesTheTravelMatrix) {
    // 0 -> 1: 10 min, 5 minor units. 1 -> 2: 20 min, 5. 0 -> 2 is not stated.
    // Closure: 0 -> 2 goes through 1: 10 + 20 = 30 min, 5 + 5 = 10. 2 -> 0 has no route: missing.
    const Currency usd = Currency::create("USD").value();
    TravelMatrix matrix = TravelMatrix::create(3, usd).value();
    ASSERT_TRUE(matrix.set(LocationIdx{0}, LocationIdx{1}, TravelLeg{10, Money(5, usd)}).ok());
    ASSERT_TRUE(matrix.set(LocationIdx{1}, LocationIdx{2}, TravelLeg{20, Money(5, usd)}).ok());
    World world;
    world.locations = {location("L-0"), location("L-1"), location("L-2")};
    world.scenes = {scene("S-0")};
    const ProblemInstance problem = build(std::move(world));
    const Result<Preprocessed> result = preprocess(problem, matrix, CompiledLocks{});
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    const TravelMatrix& closed = result.value().travel();
    const Result<TravelLeg> leg = closed.leg(LocationIdx{0}, LocationIdx{2});
    ASSERT_TRUE(leg.ok());
    EXPECT_EQ(leg.value().duration_minutes, 30);
    EXPECT_EQ(leg.value().cost, Money(10, usd));
    EXPECT_FALSE(closed.has_leg(LocationIdx{2}, LocationIdx{0}));
}

TEST(Preprocess, RejectsATravelMatrixOfAnotherLocationCount) {
    World world;
    world.locations = {location("L-0"), location("L-1")};
    world.scenes = {scene("S-0")};
    const ProblemInstance problem = build(std::move(world));
    const Result<Preprocessed> result = preprocess(problem, no_travel(3), CompiledLocks{});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

// ---- Bad locks --------------------------------------------------------------------------------

TEST(Preprocess, RejectsAPinOnADayOutsideTheHorizon) {
    for (const int bad_day : {-1, kDays}) {
        World world;
        world.scenes = {scene("S-0")};
        const Result<Preprocessed> result = run(std::move(world), locked({pin(0, bad_day, "L-A")}));
        ASSERT_FALSE(result.ok()) << bad_day;
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument) << bad_day;
    }
}

TEST(Preprocess, RejectsAPinOnASceneTheProblemDoesNotHave) {
    for (const int bad_scene : {-1, 1}) {
        World world;
        world.scenes = {scene("S-0")};
        const Result<Preprocessed> result =
            run(std::move(world), locked({pin(bad_scene, 3, "L-A")}));
        ASSERT_FALSE(result.ok()) << bad_scene;
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument) << bad_scene;
    }
}

TEST(Preprocess, RejectsTwoFixedPinsOnOneScene) {
    World world;
    world.scenes = {scene("S-0")};
    const Result<Preprocessed> result =
        run(std::move(world), locked({pin(0, 3, "L-A"), pin(0, 4, "L-B")}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(Preprocess, HandlesAProblemWithoutScenes) {
    World world;
    const Result<Preprocessed> result = run(std::move(world));
    // ProblemInstance accepts no scenes; so does preprocessing.
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_TRUE(result.value().order().empty());
    EXPECT_EQ(result.value().cluster_count(), 0);
}

// ---- Determinism --------------------------------------------------------------------------------

namespace {

World busy_world() {
    World world;
    world.cal = calendar(two_seasons());
    world.actors = {actor("A-0", 1, 12), actor("A-1")};
    world.locations = {location("L-0"), location("L-1", {days(2, 13)})};
    world.scenes = {scene("S-0", 0, {0}, 300), scene("S-1", 1, {1}, 400), scene("S-2", 0, {1}, 500),
                    scene("S-3", 1, {}, 100)};
    world.scenes[2].dependencies = {SceneIdx{0}, SceneIdx{3}};
    world.scenes[1].daylight = DaylightWindow{60, 60};
    return world;
}

}  // namespace

TEST(Preprocess, GivesIdenticalOutputForIdenticalInput) {
    const Result<Preprocessed> first = run(busy_world(), locked({pin(3, 8, "L-A")}));
    const Result<Preprocessed> second = run(busy_world(), locked({pin(3, 8, "L-A")}));
    ASSERT_TRUE(first.ok()) << first.status().to_string();
    ASSERT_TRUE(second.ok());
    const Preprocessed& a = first.value();
    const Preprocessed& b = second.value();
    ASSERT_EQ(a.scene_count(), b.scene_count());
    EXPECT_EQ(a.order(), b.order());
    EXPECT_EQ(a.cluster_count(), b.cluster_count());
    for (int i = 0; i < a.scene_count(); ++i) {
        EXPECT_EQ(a.schedulable_days(SceneIdx{i}), b.schedulable_days(SceneIdx{i})) << i;
        EXPECT_EQ(a.cluster(SceneIdx{i}), b.cluster(SceneIdx{i})) << i;
    }
}

// ---- Randomized check against a direct per-day oracle -----------------------------------------

namespace {

// One day, one scene, written out from the rules in preprocess.hpp with no bitsets and no shared
// helper: the oracle the randomized test compares against.
bool oracle_allows(const ProblemInstance& problem, const Scene& s, int day) {
    const DayIdx d{day};
    if (!s.date_restrictions.allows(d)) {
        return false;
    }
    for (const ActorIdx a : s.actors) {
        const Actor& who = problem.actors()[a.index()];
        if (!who.is_available(d) || !who.is_within_contract(d)) {
            return false;
        }
    }
    if (!problem.calendar().is_working_day(d)) {
        return false;
    }
    const Location& place = problem.locations()[s.location.index()];
    if (!place.is_available(d)) {
        return false;
    }
    const auto& dates = place.permit().permitted_dates;
    if (!dates.empty()) {
        bool inside = false;
        for (const DayRange& range : dates) {
            inside = inside || range.contains(d);
        }
        if (!inside) {
            return false;
        }
    }
    const auto light = problem.calendar().daylight_for_day(d);
    if (light && (s.daylight || place.daylight())) {
        long start = light->start().value();
        long end = light->end().value();
        if (s.daylight) {
            start =
                std::max(start, light->start().value() + long{s.daylight->minutes_after_sunrise});
            end = std::min(end, light->end().value() - long{s.daylight->minutes_before_sunset});
        }
        if (place.daylight()) {
            start = std::max(
                start, light->start().value() + long{place.daylight()->minutes_after_sunrise});
            end =
                std::min(end, light->end().value() - long{place.daylight()->minutes_before_sunset});
        }
        if (end - start < s.duration_minutes) {
            return false;
        }
    }
    return true;
}

}  // namespace

TEST(Preprocess, MatchesADirectPerDayOracleOnRandomProblems) {
    std::size_t built = 0;
    std::size_t feasible = 0;
    std::size_t infeasible = 0;
    for (std::uint32_t seed = 0; seed < 300; ++seed) {
        std::mt19937 rng(seed);
        const auto pick = [&rng](std::uint32_t bound) { return static_cast<int>(rng() % bound); };
        const auto range = [&pick]() {
            const int start = pick(kDays);
            return days(start, start + 1 + pick(kDays - start));
        };

        World world;
        world.cal = calendar(two_seasons());
        world.actors.clear();
        for (int i = 0; i < 1 + pick(3); ++i) {
            std::optional<int> start;
            std::optional<int> stop;
            if (pick(2) == 0) {
                start = pick(kDays);
                stop = *start + pick(kDays - *start);
            }
            world.actors.push_back(
                actor("A-" + std::to_string(i), start, stop, {days(0, 2 + pick(kDays - 1))}));
        }
        world.locations.clear();
        for (int i = 0; i < 1 + pick(3); ++i) {
            PermitRules permit;
            if (pick(2) == 0) {
                permit.permitted_dates = {range()};
            }
            std::optional<DaylightWindow> rule;
            if (pick(2) == 0) {
                rule = DaylightWindow{pick(121), pick(121)};
            }
            world.locations.push_back(
                location("L-" + std::to_string(i), {days(0, 3 + pick(kDays - 2))}, permit, rule));
        }
        const int scene_count = 1 + pick(6);
        for (int i = 0; i < scene_count; ++i) {
            std::vector<int> cast;
            for (int a = 0; a < static_cast<int>(world.actors.size()); ++a) {
                if (pick(2) == 0) {
                    cast.push_back(a);
                }
            }
            const int duration = 60 * (1 + pick(12));
            Scene s =
                scene("S-" + std::to_string(i),
                      pick(static_cast<std::uint32_t>(world.locations.size())), cast, duration);
            if (pick(3) == 0) {
                s.date_restrictions.permitted = {range()};
            }
            if (pick(3) == 0) {
                s.date_restrictions.prohibited = {range()};
            }
            if (pick(2) == 0) {
                s.daylight = DaylightWindow{pick(121), pick(121)};
            }
            world.scenes.push_back(std::move(s));
        }

        const auto location_count = static_cast<std::int32_t>(world.locations.size());
        Result<ProblemInstance> problem = ProblemInstance::create(
            ProblemInstance::Spec{world.scenes, world.actors, world.locations, world.cal, kDays});
        if (!problem.ok()) {
            ASSERT_EQ(problem.status().code(), StatusCode::Infeasible) << "seed " << seed;
            continue;  // the problem itself is already rejected: nothing to preprocess
        }
        ++built;
        std::vector<Days> expected(problem.value().scenes().size());
        bool any_empty = false;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            for (int day = 0; day < kDays; ++day) {
                if (oracle_allows(problem.value(), problem.value().scenes()[i], day)) {
                    expected[i].push_back(day);
                }
            }
            any_empty = any_empty || expected[i].empty();
        }

        const Result<Preprocessed> result =
            preprocess(problem.value(), no_travel(location_count), CompiledLocks{});
        if (any_empty) {
            ++infeasible;
            ASSERT_FALSE(result.ok()) << "seed " << seed;
            EXPECT_EQ(result.status().code(), StatusCode::Infeasible) << "seed " << seed;
            for (std::size_t i = 0; i < expected.size(); ++i) {
                EXPECT_EQ(contains(result.status().context().value_or(""),
                                   problem.value().scenes()[i].external_id + ":"),
                          expected[i].empty())
                    << "seed " << seed << " scene " << i;
            }
        } else {
            ++feasible;
            ASSERT_TRUE(result.ok()) << "seed " << seed << ": " << result.status().to_string();
            for (std::size_t i = 0; i < expected.size(); ++i) {
                EXPECT_EQ(set_days(result.value().schedulable_days(SceneIdx{static_cast<int>(i)})),
                          expected[i])
                    << "seed " << seed << " scene " << i;
            }
        }
    }
    // The oracle comparison must not be vacuous: both outcomes have to occur.
    EXPECT_GT(feasible, 20U);
    EXPECT_GT(infeasible, 20U);
    EXPECT_GT(built, 100U);
}
