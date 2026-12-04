#include "cuecut/engine/company_moves.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/location.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/scene.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/travel_matrix.hpp"

// M4-08: company moves. Every expected number below is worked out by hand in the comment beside
// it (minor units, whole minutes). None is copied from the program's output.
//
// The world, unless a test says otherwise (USD, minor units):
//   locations 0 STUDIO, 1 PARK, 2 DOCKS, 3 ISLAND (nobody can get there or back)
//   stated travel, both directions: STUDIO-PARK 30 min, PARK-DOCKS 45 min, STUDIO-DOCKS 120 min
//   so the closure is shorter than the stated STUDIO-DOCKS leg: STUDIO-PARK-DOCKS is 30 + 45 = 75
//   rates: 1200 per hour (so 20 per minute) and a fixed 500 per move
//   a move of m minutes therefore costs m * 1200 / 60 + 500 = 20 m + 500:
//     30 min -> 600 + 500 = 1100;  45 min -> 900 + 500 = 1400;  75 min -> 1500 + 500 = 2000.
//
// A scene's index is its position in `scene_locations`; a day lists scene indices in running order.

using cuecut::engine::CompanyMove;
using cuecut::engine::CompanyMoveCosting;
using cuecut::engine::CompanyMovePlan;
using cuecut::engine::CompanyMoveRates;
using cuecut::engine::CostBreakdown;
using cuecut::engine::CostComponent;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::Location;
using cuecut::engine::LocationIdx;
using cuecut::engine::Money;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::TravelLeg;
using cuecut::engine::TravelMatrix;

namespace {

constexpr int kStudio = 0;
constexpr int kPark = 1;
constexpr int kDocks = 2;
constexpr int kIsland = 3;
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }

LocationIdx loc(int index) { return LocationIdx{index}; }
DayRange one_day(int day) { return DayRange::create(DayIdx{day}, DayIdx{day + 1}).value(); }

// ---- The travel matrix -----------------------------------------------------------------------

TravelLeg leg(std::int32_t minutes, std::int64_t cost = 0, Currency currency = usd()) {
    return TravelLeg{minutes, Money{cost, currency}};
}

void state_both_ways(TravelMatrix& matrix, int a, int b, TravelLeg stated) {
    ASSERT_TRUE(matrix.set_symmetric(loc(a), loc(b), stated).ok());
}

// The world above, as it is STATED: STUDIO-DOCKS is the long way, 120 minutes.
TravelMatrix stated_world() {
    TravelMatrix matrix = TravelMatrix::create(4, usd()).value();
    state_both_ways(matrix, kStudio, kPark, leg(30));
    state_both_ways(matrix, kPark, kDocks, leg(45));
    state_both_ways(matrix, kStudio, kDocks, leg(120));
    return matrix;
}

// ---- The instance and the schedule -------------------------------------------------------------

constexpr int kDays = 3;

Location make_location(std::string id) {
    Location::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = {DayRange::create(DayIdx{0}, DayIdx{kDays}).value()};
    return Location::create(std::move(spec)).value();
}

Scene make_scene(std::string id, int location) {
    Scene scene;
    scene.external_id = std::move(id);
    scene.location = loc(location);
    scene.duration_minutes = 60;
    return scene;
}

// An instance with `location_ids` as its locations and one scene per entry of `scene_locations`
// (scene i is called "S<i>" and is shot at location scene_locations[i]).
ProblemInstance make_instance(const std::vector<std::string>& location_ids,
                              const std::vector<int>& scene_locations) {
    std::vector<Location> locations;
    locations.reserve(location_ids.size());
    for (const std::string& id : location_ids) {
        locations.push_back(make_location(id));
    }
    std::vector<Scene> scenes;
    scenes.reserve(scene_locations.size());
    for (std::size_t i = 0; i < scene_locations.size(); ++i) {
        scenes.push_back(make_scene("S" + std::to_string(i), scene_locations[i]));
    }
    ProblemInstance::Spec spec{std::move(scenes),
                               {},
                               std::move(locations),
                               ProductionCalendar::create(ProductionCalendar::Spec{}).value(),
                               kDays};
    return ProblemInstance::create(std::move(spec)).value();
}

ProblemInstance make_world_instance(const std::vector<int>& scene_locations) {
    return make_instance({"STUDIO", "PARK", "DOCKS", "ISLAND"}, scene_locations);
}

// `days[d]` lists the scenes of day d in running order. Every slot is one hour, back to back from
// 09:00.
Schedule make_schedule(std::int32_t scene_count, const std::vector<std::vector<int>>& days) {
    Schedule schedule = Schedule::create(kDays, scene_count).value();
    for (std::size_t d = 0; d < days.size(); ++d) {
        for (std::size_t position = 0; position < days[d].size(); ++position) {
            const auto start = static_cast<std::int32_t>(540 + 60 * position);
            const Status status = schedule.add_scene(
                DayIdx{static_cast<std::int32_t>(d)}, static_cast<std::int32_t>(position),
                Slot{SceneIdx{days[d][position]}, start, start + 60, false});
            EXPECT_TRUE(status.ok()) << status.to_string();
        }
    }
    return schedule;
}

// ---- Costing -----------------------------------------------------------------------------------

CompanyMoveRates rates(std::int64_t per_hour, std::int64_t fixed) {
    return CompanyMoveRates{usd_money(per_hour), usd_money(fixed)};
}

CompanyMoveCosting costing_for(const TravelMatrix& stated, const CompanyMoveRates& with) {
    Result<CompanyMoveCosting> made = CompanyMoveCosting::create(stated, with);
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

CompanyMoveCosting world_costing() { return costing_for(stated_world(), rates(1200, 500)); }

// The plan. When pricing fails the failure is reported and the plan is empty, so the assertions
// that follow fail too instead of reading a plan that is not there.
CompanyMovePlan plan_of(const CompanyMoveCosting& costing, const Schedule& schedule,
                        const ProblemInstance& instance) {
    Result<CompanyMovePlan> result = costing.price(schedule, instance);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    if (!result.ok()) {
        return CompanyMovePlan{{}, Money::zero(usd()), CostBreakdown{usd()}};
    }
    return std::move(result).value();
}

std::int64_t breakdown_total(const CompanyMovePlan& plan) {
    const Result<Money> total = plan.breakdown.total();
    EXPECT_TRUE(total.ok()) << total.status().to_string();
    return total.ok() ? total.value().minor_units() : std::numeric_limits<std::int64_t>::min();
}

// The context of a status, or an empty string when it has none.
std::string context_of(const Status& status) { return status.context().value_or(std::string{}); }

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

// ---- A day with no moves ------------------------------------------------------------------------

TEST(CompanyMoves, ADayWhoseScenesShareALocationHasNoMoves) {
    // Day 0: STUDIO, STUDIO, STUDIO. Every neighbouring pair is at one location: no move.
    // Day 1: one scene, so no pair. Day 2: nothing. Total 0, no line.
    const ProblemInstance instance = make_world_instance({kStudio, kStudio, kStudio, kPark});
    const Schedule schedule = make_schedule(4, {{0, 1, 2}, {3}, {}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);
    EXPECT_TRUE(plan.moves.empty());
    EXPECT_TRUE(plan.breakdown.empty());
    EXPECT_EQ(plan.total, Money::zero(usd()));
}

TEST(CompanyMoves, AnEmptyScheduleHasNoMoves) {
    const ProblemInstance instance = make_world_instance({kStudio, kPark});
    const Schedule schedule = make_schedule(2, {});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);
    EXPECT_TRUE(plan.moves.empty());
    EXPECT_EQ(plan.total, Money::zero(usd()));
}

TEST(CompanyMoves, NoMoveIsChargedBetweenTheLastSceneOfADayAndTheFirstOfTheNext) {
    // Day 0 ends at STUDIO and day 1 starts at DOCKS, but a move is two consecutive scenes on the
    // SAME day: these two are on different days, so nothing is charged.
    const ProblemInstance instance = make_world_instance({kStudio, kDocks});
    const Schedule schedule = make_schedule(2, {{0}, {1}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);
    EXPECT_TRUE(plan.moves.empty());
    EXPECT_EQ(plan.total, Money::zero(usd()));
}

// ---- One move -----------------------------------------------------------------------------------

TEST(CompanyMoves, OneMoveIsTravelTimeAtTheRatePlusTheFixedCharge) {
    // Day 1: S0 at STUDIO, then S1 at PARK. STUDIO to PARK is 30 minutes.
    //   travel charge = 30 * 1200 / 60 = 600; fixed charge 500; the move costs 1100.
    const ProblemInstance instance = make_world_instance({kStudio, kPark});
    const Schedule schedule = make_schedule(2, {{}, {0, 1}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);

    ASSERT_EQ(plan.moves.size(), 1U);
    const CompanyMove& move = plan.moves[0];
    EXPECT_EQ(move.day, DayIdx{1});
    EXPECT_EQ(move.from_scene, SceneIdx{0});
    EXPECT_EQ(move.to_scene, SceneIdx{1});
    EXPECT_EQ(move.from_location, loc(kStudio));
    EXPECT_EQ(move.to_location, loc(kPark));
    EXPECT_EQ(move.travel_minutes, 30);
    EXPECT_EQ(move.travel_charge, usd_money(600));
    EXPECT_EQ(move.fixed_charge, usd_money(500));
    EXPECT_EQ(move.amount, usd_money(1100));

    // One COMPANY_MOVE line, charged to the location moved TO, on the day of the move.
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    const auto& line = plan.breakdown.lines()[0];
    EXPECT_EQ(line.component(), CostComponent::CompanyMove);
    EXPECT_EQ(line.resource_id(), "PARK");
    EXPECT_EQ(line.days(), one_day(1));
    EXPECT_EQ(line.amount(), usd_money(1100));
    EXPECT_FALSE(line.note().empty());

    EXPECT_EQ(plan.total, usd_money(1100));
    EXPECT_EQ(breakdown_total(plan), 1100);
}

TEST(CompanyMoves, TheMoveIsPricedInTheDirectionItIsMade) {
    // Travel is directional. PARK to STUDIO is a slow one-way road: 50 minutes, where STUDIO to
    // PARK stays 30. Day 0 goes STUDIO -> PARK -> STUDIO.
    //   STUDIO to PARK: 30 * 20 + 500 = 1100.   PARK to STUDIO: 50 * 20 + 500 = 1500.
    TravelMatrix matrix = stated_world();
    ASSERT_TRUE(matrix.set(loc(kPark), loc(kStudio), leg(50)).ok());
    const ProblemInstance instance = make_world_instance({kStudio, kPark, kStudio});
    const Schedule schedule = make_schedule(3, {{0, 1, 2}});
    const CompanyMovePlan plan = plan_of(costing_for(matrix, rates(1200, 500)), schedule, instance);
    ASSERT_EQ(plan.moves.size(), 2U);
    EXPECT_EQ(plan.moves[0].amount, usd_money(1100));
    EXPECT_EQ(plan.moves[1].amount, usd_money(1500));
    EXPECT_EQ(plan.total, usd_money(2600));  // 1100 + 1500
}

// ---- Three moves --------------------------------------------------------------------------------

TEST(CompanyMoves, ThreeMovesAreEachPricedAndInRunningOrder) {
    // Day 0: STUDIO, PARK, DOCKS, PARK.
    //   STUDIO -> PARK: 30 min, 600 + 500 = 1100
    //   PARK -> DOCKS:  45 min, 900 + 500 = 1400
    //   DOCKS -> PARK:  45 min, 900 + 500 = 1400
    //   total 1100 + 1400 + 1400 = 3900. Charged to PARK (1100), DOCKS (1400), PARK (1400).
    const ProblemInstance instance = make_world_instance({kStudio, kPark, kDocks, kPark});
    const Schedule schedule = make_schedule(4, {{0, 1, 2, 3}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);

    ASSERT_EQ(plan.moves.size(), 3U);
    EXPECT_EQ(plan.moves[0].amount, usd_money(1100));
    EXPECT_EQ(plan.moves[1].amount, usd_money(1400));
    EXPECT_EQ(plan.moves[2].amount, usd_money(1400));
    EXPECT_EQ(plan.moves[0].to_scene, SceneIdx{1});
    EXPECT_EQ(plan.moves[1].to_scene, SceneIdx{2});
    EXPECT_EQ(plan.moves[2].to_scene, SceneIdx{3});

    ASSERT_EQ(plan.breakdown.lines().size(), 3U);
    EXPECT_EQ(plan.breakdown.lines()[0].resource_id(), "PARK");
    EXPECT_EQ(plan.breakdown.lines()[1].resource_id(), "DOCKS");
    EXPECT_EQ(plan.breakdown.lines()[2].resource_id(), "PARK");

    EXPECT_EQ(plan.total, usd_money(3900));
    EXPECT_EQ(breakdown_total(plan), 3900);
    EXPECT_EQ(plan.breakdown.total_for(CostComponent::CompanyMove).value(), usd_money(3900));
    EXPECT_EQ(plan.breakdown.total_for_resource("PARK").value(), usd_money(2500));  // 1100 + 1400
    EXPECT_EQ(plan.breakdown.total_for_resource("DOCKS").value(), usd_money(1400));
}

TEST(CompanyMoves, MovesOnSeveralDaysAreEachChargedToTheirOwnDay) {
    // Day 0: STUDIO, PARK (one move, 1100). Day 1: PARK, PARK (none). Day 2: DOCKS, PARK (one
    // move, 45 min, 1400). Total 2500; the lines are on days 0 and 2.
    const ProblemInstance instance =
        make_world_instance({kStudio, kPark, kPark, kPark, kDocks, kPark});
    const Schedule schedule = make_schedule(6, {{0, 1}, {2, 3}, {4, 5}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);
    ASSERT_EQ(plan.breakdown.lines().size(), 2U);
    EXPECT_EQ(plan.breakdown.lines()[0].days(), one_day(0));
    EXPECT_EQ(plan.breakdown.lines()[1].days(), one_day(2));
    EXPECT_EQ(plan.moves[0].day, DayIdx{0});
    EXPECT_EQ(plan.moves[1].day, DayIdx{2});
    EXPECT_EQ(plan.total, usd_money(2500));
}

// ---- The closure
// ----------------------------------------------------------------------------------

TEST(CompanyMoves, TheClosuresShorterIndirectRouteIsUsed) {
    // The STUDIO-DOCKS leg is STATED as 120 minutes, but STUDIO-PARK-DOCKS is 30 + 45 = 75.
    //   by the stated leg: 120 * 20 + 500 = 2900.   by the closure: 75 * 20 + 500 = 2000.
    // The move is priced by the closure, in both directions.
    const ProblemInstance instance = make_world_instance({kStudio, kDocks});
    const CompanyMovePlan there = plan_of(world_costing(), make_schedule(2, {{0, 1}}), instance);
    const CompanyMovePlan back = plan_of(world_costing(), make_schedule(2, {{1, 0}}), instance);
    ASSERT_EQ(there.moves.size(), 1U);
    ASSERT_EQ(back.moves.size(), 1U);
    EXPECT_EQ(there.moves[0].travel_minutes, 75);
    EXPECT_EQ(there.moves[0].amount, usd_money(2000));
    EXPECT_EQ(back.moves[0].travel_minutes, 75);
    EXPECT_EQ(back.moves[0].amount, usd_money(2000));
}

TEST(CompanyMoves, APairWithOnlyAnIndirectRouteIsPricedNotReportedMissing) {
    // STUDIO-DOCKS is not stated at all; only STUDIO-PARK (30) and PARK-DOCKS (45) are. There IS
    // a route, 75 minutes, so the move costs 75 * 20 + 500 = 2000 and is not an error.
    TravelMatrix matrix = TravelMatrix::create(4, usd()).value();
    state_both_ways(matrix, kStudio, kPark, leg(30));
    state_both_ways(matrix, kPark, kDocks, leg(45));
    ASSERT_FALSE(matrix.has_leg(loc(kStudio), loc(kDocks)));
    const ProblemInstance instance = make_world_instance({kStudio, kDocks});
    const CompanyMovePlan plan =
        plan_of(costing_for(matrix, rates(1200, 500)), make_schedule(2, {{0, 1}}), instance);
    ASSERT_EQ(plan.moves.size(), 1U);
    EXPECT_EQ(plan.moves[0].travel_minutes, 75);
    EXPECT_EQ(plan.total, usd_money(2000));
}

// ---- A move with no path
// --------------------------------------------------------------------------

TEST(CompanyMoves, AMoveBetweenLocationsWithNoPathIsAnErrorNotZero) {
    // ISLAND is joined to nothing. STUDIO -> ISLAND has no known travel time: an error that names
    // the day and both locations, and no plan at all (never a plan that charges 0 for it).
    const ProblemInstance instance = make_world_instance({kStudio, kIsland});
    const Schedule schedule = make_schedule(2, {{}, {}, {0, 1}});
    const Result<CompanyMovePlan> result = world_costing().price(schedule, instance);
    ASSERT_FALSE(result.ok());
    const Status& status = result.status();
    EXPECT_EQ(status.code(), StatusCode::NotFound) << status.to_string();
    EXPECT_TRUE(contains(context_of(status), "day 2")) << status.to_string();
    EXPECT_TRUE(contains(context_of(status), "STUDIO")) << status.to_string();
    EXPECT_TRUE(contains(context_of(status), "ISLAND")) << status.to_string();
}

TEST(CompanyMoves, ANoPathIsAnErrorEvenWhenOtherMovesCanBePriced) {
    // Day 0: STUDIO, PARK (priceable), ISLAND (no path from PARK). The good move does not hide
    // the bad one.
    const ProblemInstance instance = make_world_instance({kStudio, kPark, kIsland});
    const Result<CompanyMovePlan> result =
        world_costing().price(make_schedule(3, {{0, 1, 2}}), instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
}

TEST(CompanyMoves, ANoPathInOnlyOneDirectionIsAnError) {
    // Only STUDIO -> PARK is stated (a one-way road). Going there is priced: 30 * 20 + 500 =
    // 1100. Coming back has no route: an error.
    TravelMatrix matrix = TravelMatrix::create(2, usd()).value();
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30)).ok());
    const CompanyMoveCosting costing = costing_for(matrix, rates(1200, 500));
    const ProblemInstance instance = make_instance({"STUDIO", "PARK"}, {0, 1});

    const CompanyMovePlan there = plan_of(costing, make_schedule(2, {{0, 1}}), instance);
    EXPECT_EQ(there.total, usd_money(1100));

    const Result<CompanyMovePlan> back = costing.price(make_schedule(2, {{1, 0}}), instance);
    ASSERT_FALSE(back.ok());
    EXPECT_EQ(back.status().code(), StatusCode::NotFound);
}

TEST(CompanyMoves, EveryUnpriceableMoveIsCountedAndTheFirstIsNamed) {
    // Day 0: STUDIO, ISLAND, STUDIO, ISLAND: three moves, none with a path. The context names the
    // first (STUDIO to ISLAND, day 0) and says how many there are.
    const ProblemInstance instance = make_world_instance({kStudio, kIsland, kStudio, kIsland});
    const Result<CompanyMovePlan> result =
        world_costing().price(make_schedule(4, {{0, 1, 2, 3}}), instance);
    ASSERT_FALSE(result.ok());
    EXPECT_TRUE(contains(context_of(result.status()), "day 0")) << result.status().to_string();
    EXPECT_TRUE(contains(result.status().message(), "3")) << result.status().to_string();
}

// ---- Rounding and the rate
// -----------------------------------------------------------------------------

namespace {

struct RoundingCase {
    std::int64_t rate_per_hour;
    std::int32_t minutes;
    std::int64_t fixed;
    std::int64_t expected;
};

// Two locations with a stated leg of `minutes`, and one move from the first to the second.
CompanyMovePlan plan_for_one_leg(const RoundingCase& c) {
    TravelMatrix matrix = TravelMatrix::create(2, usd()).value();
    EXPECT_TRUE(matrix.set(loc(0), loc(1), leg(c.minutes)).ok());
    const CompanyMoveCosting costing = costing_for(matrix, rates(c.rate_per_hour, c.fixed));
    const ProblemInstance instance = make_instance({"A", "B"}, {0, 1});
    return plan_of(costing, make_schedule(2, {{0, 1}}), instance);
}

}  // namespace

TEST(CompanyMoves, TheTravelChargeIsRoundedHalfUpOncePerMove) {
    // charge = rate * minutes / 60, to the nearest minor unit, an exact tie going up; then the
    // fixed charge is added to the ROUNDED charge.
    const std::vector<RoundingCase> cases = {
        {1000, 60, 0, 1000},  // 60000 / 60 = 1000 exactly
        {1000, 7, 0, 117},    // 7000 / 60 = 116.67 -> 117
        {1000, 1, 0, 17},     // 1000 / 60 = 16.67 -> 17
        {1000, 29, 0, 483},   // 29000 / 60 = 483.33 -> 483
        {1, 30, 0, 1},        // 30 / 60 = 0.5, a tie -> up -> 1
        {1, 29, 0, 0},        // 29 / 60 = 0.48 -> 0
        {1, 31, 0, 1},        // 31 / 60 = 0.52 -> 1
        {1000, 7, 250, 367},  // 117 + 250
    };
    for (const RoundingCase& c : cases) {
        const CompanyMovePlan plan = plan_for_one_leg(c);
        ASSERT_EQ(plan.moves.size(), 1U);
        EXPECT_EQ(plan.moves[0].amount, usd_money(c.expected))
            << "rate " << c.rate_per_hour << " minutes " << c.minutes << " fixed " << c.fixed;
        EXPECT_EQ(plan.total, usd_money(c.expected));
    }
}

TEST(CompanyMoves, AZeroMinuteLegBetweenDifferentLocationsIsStillAMoveWithTheFixedCharge) {
    // The locations differ, so it is a move even if the travel takes 0 minutes: 0 + 500 = 500.
    const CompanyMovePlan plan = plan_for_one_leg({1200, 0, 500, 500});
    ASSERT_EQ(plan.moves.size(), 1U);
    EXPECT_EQ(plan.moves[0].travel_minutes, 0);
    EXPECT_EQ(plan.moves[0].travel_charge, usd_money(0));
    EXPECT_EQ(plan.moves[0].amount, usd_money(500));
}

TEST(CompanyMoves, FreeRatesStillRecordTheMoveAsAZeroLine) {
    // Rate 0 and fixed charge 0 is a legal configuration: moves are free, but still visible as a
    // line of amount 0, so the breakdown shows a move happened.
    const CompanyMovePlan plan = plan_for_one_leg({0, 30, 0, 0});
    ASSERT_EQ(plan.moves.size(), 1U);
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    EXPECT_EQ(plan.breakdown.lines()[0].amount(), usd_money(0));
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(CompanyMoves, TheTravelMatrixCostAndCurrencyDoNotEnterTheMoveCharge) {
    // The leg's own `cost` (9999 EUR here) is not a move charge: only its minutes are used. The
    // plan is in the currency of the RATES (USD), whatever currency the matrix is in.
    //   30 * 1200 / 60 + 500 = 1100.
    TravelMatrix matrix = TravelMatrix::create(2, eur()).value();
    ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30, 9999, eur())).ok());
    const CompanyMoveCosting costing = costing_for(matrix, rates(1200, 500));
    const ProblemInstance instance = make_instance({"A", "B"}, {0, 1});
    const CompanyMovePlan plan = plan_of(costing, make_schedule(2, {{0, 1}}), instance);
    EXPECT_EQ(plan.total, usd_money(1100));
    EXPECT_EQ(plan.breakdown.currency(), usd());
}

// ---- Bad input
// ------------------------------------------------------------------------------------------

TEST(CompanyMoves, CreateRejectsNegativeOrMixedCurrencyRates) {
    const TravelMatrix matrix = stated_world();
    const auto code = [&matrix](const CompanyMoveRates& r) {
        return CompanyMoveCosting::create(matrix, r).status().code();
    };
    EXPECT_EQ(code(rates(-1, 500)), StatusCode::InvalidArgument);
    EXPECT_EQ(code(rates(1200, -1)), StatusCode::InvalidArgument);
    EXPECT_EQ(code(CompanyMoveRates{usd_money(1200), Money{500, eur()}}),
              StatusCode::InvalidArgument);
    EXPECT_EQ(code(rates(0, 0)), StatusCode::Ok);
}

TEST(CompanyMoves, PriceRejectsAScheduleThatIsNotForTheInstance) {
    // The instance has 2 scenes; the schedule was made for 3.
    const ProblemInstance instance = make_world_instance({kStudio, kPark});
    const Result<CompanyMovePlan> result =
        world_costing().price(make_schedule(3, {{0, 1}}), instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(CompanyMoves, PriceRejectsATravelMatrixThatIsNotForTheInstancesLocations) {
    // The matrix covers 4 locations; this instance has 2.
    const ProblemInstance instance = make_instance({"STUDIO", "PARK"}, {0, 1});
    const Result<CompanyMovePlan> result =
        world_costing().price(make_schedule(2, {{0, 1}}), instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(CompanyMoves, AnOverflowingChargeIsAnErrorNotAWrappedNumber) {
    // rate * minutes does not fit in int64 (kMax * 30).
    {
        TravelMatrix matrix = TravelMatrix::create(2, usd()).value();
        ASSERT_TRUE(matrix.set(loc(0), loc(1), leg(30)).ok());
        const CompanyMoveCosting costing = costing_for(matrix, rates(kMax, 0));
        const Result<CompanyMovePlan> result =
            costing.price(make_schedule(2, {{0, 1}}), make_instance({"A", "B"}, {0, 1}));
        ASSERT_FALSE(result.ok());
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    }
    // Two moves (A to B, then B to A) of kMax / 2 + 1 each (a fixed charge, rate 0): each fits,
    // but together they add up to kMax + 1.
    {
        TravelMatrix matrix = TravelMatrix::create(2, usd()).value();
        state_both_ways(matrix, 0, 1, leg(10));
        const CompanyMoveCosting costing = costing_for(matrix, rates(0, kMax / 2 + 1));
        const ProblemInstance instance = make_instance({"A", "B"}, {0, 1, 0});
        const Result<CompanyMovePlan> result =
            costing.price(make_schedule(3, {{0, 1, 2}}), instance);
        ASSERT_FALSE(result.ok());
        EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    }
}

// ---- Behaviour that every schedule relies on
// ------------------------------------------------------------

TEST(CompanyMoves, PricingTwiceGivesTheSamePlanAndLeavesTheInputsUnchanged) {
    const ProblemInstance instance = make_world_instance({kStudio, kPark, kDocks, kPark});
    const Schedule schedule = make_schedule(4, {{0, 1, 2, 3}});
    const std::uint64_t hash_before = schedule.hash();
    const CompanyMoveCosting costing = world_costing();
    const CompanyMovePlan first = plan_of(costing, schedule, instance);
    const CompanyMovePlan second = plan_of(costing, schedule, instance);
    EXPECT_EQ(first.breakdown.lines(), second.breakdown.lines());
    EXPECT_EQ(first.total, second.total);
    EXPECT_EQ(schedule.hash(), hash_before);
}

TEST(CompanyMoves, TheLinesAndTheMovesAddUpToTheTotal) {
    const ProblemInstance instance =
        make_world_instance({kStudio, kPark, kDocks, kStudio, kPark, kDocks});
    const Schedule schedule = make_schedule(6, {{0, 1, 2}, {3, 4, 5}});
    const CompanyMovePlan plan = plan_of(world_costing(), schedule, instance);
    // Day 0: 1100 + 1400. Day 1: the same. Total 5000.
    std::int64_t sum_of_moves = 0;
    for (const CompanyMove& move : plan.moves) {
        sum_of_moves += move.amount.minor_units();
        EXPECT_EQ(move.travel_charge.minor_units() + move.fixed_charge.minor_units(),
                  move.amount.minor_units());
    }
    EXPECT_EQ(sum_of_moves, 5000);
    EXPECT_EQ(plan.total, usd_money(5000));
    EXPECT_EQ(breakdown_total(plan), 5000);
    EXPECT_EQ(plan.moves.size(), plan.breakdown.lines().size());
}
