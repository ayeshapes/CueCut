#include "cuecut/engine/location_fees.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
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

// M4-10: location fees. Every expected number below is worked out by hand in the comment beside
// it (minor units, whole days). None is copied from the program's output.
//
// The world, unless a test says otherwise (USD, minor units):
//   locations 0 STUDIO, 1 PARK, 2 DOCKS
//   fees per day it is used: STUDIO 5000, PARK 3200, DOCKS 2000
//   a horizon of 5 days (day 0 to day 4)
//
// A scene's index is its position in `scene_locations`; a day lists scene indices in running order.
// A location is paid ONCE for every day on which at least one scene is shot there: what counts is
// the pair (day, location), not the number of scenes.

using cuecut::engine::CostComponent;
using cuecut::engine::Currency;
using cuecut::engine::DayIdx;
using cuecut::engine::Location;
using cuecut::engine::LocationDayCharge;
using cuecut::engine::LocationFee;
using cuecut::engine::LocationFeePlan;
using cuecut::engine::LocationFees;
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

namespace {

constexpr int kStudio = 0;
constexpr int kPark = 1;
constexpr int kDocks = 2;
constexpr int kDays = 5;
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

Currency usd() { return Currency::create("USD").value(); }
Currency eur() { return Currency::create("EUR").value(); }
Money usd_money(std::int64_t minor_units) { return Money{minor_units, usd()}; }

LocationIdx loc(int index) { return LocationIdx{index}; }

LocationFee fee(int location, std::int64_t minor_units) {
    return LocationFee{loc(location), usd_money(minor_units)};
}

// STUDIO 5000, PARK 3200, DOCKS 2000, in this order.
std::vector<LocationFee> world_fees() {
    return {fee(kStudio, 5000), fee(kPark, 3200), fee(kDocks, 2000)};
}

LocationFees fees_of(std::vector<LocationFee> fees) {
    Result<LocationFees> made = LocationFees::create(usd(), std::move(fees));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

// ---- The instance and the schedule -------------------------------------------------------------

Location make_location(std::string id) {
    Location::Spec spec;
    spec.external_id = std::move(id);
    return Location::create(std::move(spec)).value();
}

Scene make_scene(std::string id, int location) {
    Scene scene;
    scene.external_id = std::move(id);
    scene.location = loc(location);
    scene.duration_minutes = 60;
    return scene;
}

// An instance with the three locations of the world and one scene per entry of `scene_locations`
// (scene i is called "S<i>" and is shot at location scene_locations[i]).
ProblemInstance make_instance(const std::vector<int>& scene_locations,
                              std::int32_t day_count = kDays) {
    std::vector<Location> locations;
    for (const char* id : {"STUDIO", "PARK", "DOCKS"}) {
        locations.push_back(make_location(id));
    }
    std::vector<Scene> scenes;
    for (std::size_t i = 0; i < scene_locations.size(); ++i) {
        scenes.push_back(make_scene("S" + std::to_string(i), scene_locations[i]));
    }
    ProblemInstance::Spec spec{std::move(scenes),
                               {},
                               std::move(locations),
                               ProductionCalendar::create(ProductionCalendar::Spec{}).value(),
                               day_count};
    return ProblemInstance::create(std::move(spec)).value();
}

// `days[d]` lists the scenes of day d in running order. Every slot is one hour, back to back from
// 09:00. A scene that no day lists is not placed.
Schedule make_schedule(std::int32_t scene_count, const std::vector<std::vector<int>>& days,
                       std::int32_t day_count = kDays) {
    Schedule schedule = Schedule::create(day_count, scene_count).value();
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

// The plan. When pricing fails the failure is reported and the plan is empty, so the assertions
// that follow fail too instead of reading a plan that is not there.
LocationFeePlan plan_of(const LocationFees& fees, const Schedule& schedule,
                        const ProblemInstance& instance) {
    Result<LocationFeePlan> result = fees.price(schedule, instance);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    if (!result.ok()) {
        return LocationFeePlan{{}, Money::zero(usd()), cuecut::engine::CostBreakdown{usd()}};
    }
    return std::move(result).value();
}

std::int64_t sum_of_lines(const LocationFeePlan& plan) {
    std::int64_t sum = 0;
    for (const auto& line : plan.breakdown.lines()) {
        sum += line.amount().minor_units();
    }
    return sum;
}

std::int64_t sum_of_charges(const LocationFeePlan& plan) {
    std::int64_t sum = 0;
    for (const LocationDayCharge& charge : plan.charges) {
        sum += charge.amount.minor_units();
    }
    return sum;
}

void expect_same_charge(const LocationDayCharge& a, const LocationDayCharge& b) {
    EXPECT_EQ(a.day, b.day);
    EXPECT_EQ(a.location, b.location);
    EXPECT_EQ(a.amount, b.amount);
}

std::string context_of(const Status& status) { return status.context().value_or(std::string{}); }

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

}  // namespace

// ---- Creating ----------------------------------------------------------------------------------

TEST(LocationFees, CreateRejectsAFeeForAnInvalidLocationIndex) {
    // A default LocationIdx is -1, which is not a position in any vector.
    const Result<LocationFees> made =
        LocationFees::create(usd(), {LocationFee{LocationIdx{}, usd_money(100)}});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(LocationFees, CreateRejectsANegativeFeeButAcceptsZero) {
    // -1 is below zero: refused. 0 is the boundary: a free location is allowed.
    const Result<LocationFees> negative = LocationFees::create(usd(), {fee(kStudio, -1)});
    ASSERT_FALSE(negative.ok());
    EXPECT_EQ(negative.status().code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(LocationFees::create(usd(), {fee(kStudio, 0)}).ok());
}

TEST(LocationFees, CreateRejectsAFeeInAnotherCurrency) {
    // The costing is USD; a 5000 fee in EUR is not converted, it is refused.
    const Result<LocationFees> made =
        LocationFees::create(usd(), {LocationFee{loc(kStudio), Money{5000, eur()}}});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::InvalidArgument);
}

TEST(LocationFees, CreateRejectsTwoFeesForOneLocation) {
    // PARK (index 1) is given twice: AlreadyExists, and the context names the index.
    const Result<LocationFees> made =
        LocationFees::create(usd(), {fee(kStudio, 5000), fee(kPark, 3200), fee(kPark, 100)});
    ASSERT_FALSE(made.ok());
    EXPECT_EQ(made.status().code(), StatusCode::AlreadyExists);
    EXPECT_TRUE(contains(context_of(made.status()), "1")) << context_of(made.status());
}

// ---- Pricing: how many charges -----------------------------------------------------------------

TEST(LocationFees, AnEmptyScheduleCostsNothing) {
    // No scene is placed, so no location is used: no charge, total 0, no line. No fees at all is
    // valid when nothing is used.
    const ProblemInstance instance = make_instance({});
    const Schedule schedule = make_schedule(0, {});
    const LocationFeePlan plan = plan_of(fees_of({}), schedule, instance);
    EXPECT_TRUE(plan.charges.empty());
    EXPECT_TRUE(plan.breakdown.empty());
    EXPECT_EQ(plan.total, Money::zero(usd()));
}

TEST(LocationFees, OneSceneIsChargedOneFeeAsOneLineForItsDay) {
    // One scene at STUDIO on day 1: one charge of 5000, the single day [1, 2), charged to "STUDIO".
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(1, {{}, {0}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);

    ASSERT_EQ(plan.charges.size(), 1U);
    EXPECT_EQ(plan.charges[0].day, DayIdx{1});
    EXPECT_EQ(plan.charges[0].location, loc(kStudio));
    EXPECT_EQ(plan.charges[0].amount, usd_money(5000));
    EXPECT_EQ(plan.total, usd_money(5000));

    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    const auto& line = plan.breakdown.lines()[0];
    EXPECT_EQ(line.component(), CostComponent::Location);
    EXPECT_EQ(line.resource_id(), "STUDIO");
    EXPECT_EQ(line.days().start(), DayIdx{1});
    EXPECT_EQ(line.days().end(), DayIdx{2});
    EXPECT_EQ(line.amount(), usd_money(5000));
}

TEST(LocationFees, SeveralScenesAtOneLocationOnOneDayAreChargedOnce) {
    // Three scenes at STUDIO on day 0: one flat fee per location and day, not per scene.
    // 1 * 5000 = 5000 (and not 3 * 5000 = 15000).
    const ProblemInstance instance = make_instance({kStudio, kStudio, kStudio});
    const Schedule schedule = make_schedule(3, {{0, 1, 2}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);
    EXPECT_EQ(plan.charges.size(), 1U);
    EXPECT_EQ(plan.total, usd_money(5000));
}

TEST(LocationFees, ALocationIsChargedOnEveryDayItIsUsedIncludingTheFirstAndLast) {
    // STUDIO on day 0 (first day of the horizon), day 2 and day 4 (the last, kDays - 1).
    // Three location-days: 3 * 5000 = 15000. Day 1 and day 3 have no scene and cost nothing.
    const ProblemInstance instance = make_instance({kStudio, kStudio, kStudio});
    const Schedule schedule = make_schedule(3, {{0}, {}, {1}, {}, {2}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);
    ASSERT_EQ(plan.charges.size(), 3U);
    EXPECT_EQ(plan.charges[0].day, DayIdx{0});
    EXPECT_EQ(plan.charges[1].day, DayIdx{2});
    EXPECT_EQ(plan.charges[2].day, DayIdx{4});
    EXPECT_EQ(plan.total, usd_money(15000));
    ASSERT_EQ(plan.breakdown.lines().size(), 3U);
    EXPECT_EQ(plan.breakdown.lines()[2].days().start(), DayIdx{4});
    EXPECT_EQ(plan.breakdown.lines()[2].days().end(), DayIdx{5});
}

TEST(LocationFees, ChargesAreOrderedByDayThenByLocationIndex) {
    // Scenes: 0 PARK, 1 DOCKS, 2 STUDIO. Day 0: PARK. Day 1: DOCKS is shot BEFORE STUDIO.
    // By day then location index: (0, PARK 3200), (1, STUDIO 5000), (1, DOCKS 2000).
    // Total 3200 + 5000 + 2000 = 10200.
    const ProblemInstance instance = make_instance({kPark, kDocks, kStudio});
    const Schedule schedule = make_schedule(3, {{0}, {1, 2}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);
    ASSERT_EQ(plan.charges.size(), 3U);
    EXPECT_EQ(plan.charges[0].location, loc(kPark));
    EXPECT_EQ(plan.charges[1].location, loc(kStudio));
    EXPECT_EQ(plan.charges[2].location, loc(kDocks));
    EXPECT_EQ(plan.charges[0].amount, usd_money(3200));
    EXPECT_EQ(plan.charges[1].amount, usd_money(5000));
    EXPECT_EQ(plan.charges[2].amount, usd_money(2000));
    EXPECT_EQ(plan.total, usd_money(10200));
    ASSERT_EQ(plan.breakdown.lines().size(), 3U);
    EXPECT_EQ(plan.breakdown.lines()[0].resource_id(), "PARK");
    EXPECT_EQ(plan.breakdown.lines()[1].resource_id(), "STUDIO");
    EXPECT_EQ(plan.breakdown.lines()[2].resource_id(), "DOCKS");
}

TEST(LocationFees, AFreeLocationStillGetsItsZeroLine) {
    // A fee of 0 is a decision, not a gap: the use is visible as a line of 0.
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(1, {{0}});
    const LocationFeePlan plan = plan_of(fees_of({fee(kStudio, 0)}), schedule, instance);
    ASSERT_EQ(plan.breakdown.lines().size(), 1U);
    EXPECT_EQ(plan.breakdown.lines()[0].amount(), usd_money(0));
    EXPECT_EQ(plan.total, usd_money(0));
}

TEST(LocationFees, TheLinesSumToTheTotal) {
    // Day 0: STUDIO + PARK = 5000 + 3200 = 8200. Day 1: PARK + DOCKS = 3200 + 2000 = 5200.
    // Day 3: STUDIO = 5000. Total 8200 + 5200 + 5000 = 18400, in 5 lines.
    const ProblemInstance instance = make_instance({kStudio, kPark, kPark, kDocks, kStudio});
    const Schedule schedule = make_schedule(5, {{0, 1}, {2, 3}, {}, {4}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);
    EXPECT_EQ(plan.total, usd_money(18400));

    EXPECT_EQ(plan.breakdown.lines().size(), 5U);
    EXPECT_EQ(sum_of_lines(plan), 18400);
    ASSERT_TRUE(plan.breakdown.total().ok());
    EXPECT_EQ(plan.breakdown.total().value(), plan.total);

    EXPECT_EQ(sum_of_charges(plan), 18400);
}

TEST(LocationFees, ALocationThatIsNeverUsedNeedsNoFee) {
    // Only STUDIO is used, and only STUDIO has a fee: PARK and DOCKS are never looked up.
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(1, {{0}});
    const LocationFeePlan plan = plan_of(fees_of({fee(kStudio, 5000)}), schedule, instance);
    EXPECT_EQ(plan.total, usd_money(5000));
}

TEST(LocationFees, ASceneThatIsNotPlacedIsNotCharged) {
    // Scene 1 (PARK) is not in the schedule: pricing a PARTIAL schedule charges what is placed.
    // (Refusing a partial schedule is the evaluator's job, not this one's.) 1 * 5000 = 5000.
    const ProblemInstance instance = make_instance({kStudio, kPark});
    const Schedule schedule = make_schedule(2, {{0}});
    const LocationFeePlan plan = plan_of(fees_of(world_fees()), schedule, instance);
    EXPECT_EQ(plan.total, usd_money(5000));
}

// ---- Pricing: errors ---------------------------------------------------------------------------

TEST(LocationFees, AUsedLocationWithNoFeeIsNotFoundAndTheWholeScheduleIsScanned) {
    // Only STUDIO has a fee. PARK is used on day 0 and day 1, DOCKS on day 2: three location-days
    // cannot be priced. The first by day then location is (day 0, PARK). Nothing is returned, and
    // STUDIO's priced day does not hide them.
    const ProblemInstance instance = make_instance({kStudio, kPark, kPark, kDocks});
    const Schedule schedule = make_schedule(4, {{0, 1}, {2}, {3}});
    const Result<LocationFeePlan> result = fees_of({fee(kStudio, 5000)}).price(schedule, instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
    EXPECT_TRUE(contains(result.status().message(), "3")) << result.status().message();
    EXPECT_TRUE(contains(context_of(result.status()), "PARK")) << context_of(result.status());
    EXPECT_TRUE(contains(context_of(result.status()), "day=0")) << context_of(result.status());
}

TEST(LocationFees, AFeeForALocationTheInstanceDoesNotHaveIsNotFound) {
    // The instance has 3 locations (0 to 2); a fee for index 3 is for another project.
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(1, {{0}});
    const Result<LocationFeePlan> result =
        fees_of({fee(kStudio, 5000), fee(3, 100)}).price(schedule, instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::NotFound);
}

TEST(LocationFees, AScheduleWithAnotherNumberOfScenesIsInvalidArgument) {
    // The instance has 1 scene, the schedule room for 2.
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(2, {{0}});
    const Result<LocationFeePlan> result = fees_of(world_fees()).price(schedule, instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(LocationFees, AScheduleWithAnotherNumberOfDaysIsInvalidArgument) {
    // The instance has 5 days, the schedule 4.
    const ProblemInstance instance = make_instance({kStudio});
    const Schedule schedule = make_schedule(1, {{0}}, 4);
    const Result<LocationFeePlan> result = fees_of(world_fees()).price(schedule, instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(LocationFees, ATotalThatDoesNotFitInInt64IsInvalidArgumentAndNeverWraps) {
    // STUDIO and PARK on day 0 at 2^62 each: 2^62 + 2^62 = 2^63, one more than int64 holds.
    // kMax / 2 = 2^62 - 1 (integer division), so 2^62 = kMax / 2 + 1.
    const ProblemInstance instance = make_instance({kStudio, kPark});
    const Schedule schedule = make_schedule(2, {{0, 1}});
    const std::int64_t half = kMax / 2 + 1;
    const Result<LocationFeePlan> result =
        fees_of({fee(kStudio, half), fee(kPark, half)}).price(schedule, instance);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(LocationFees, ATotalOfExactlyInt64MaxIsAccepted) {
    // The boundary: (kMax - 1) + 1 = kMax fits, so it is priced and not refused.
    const ProblemInstance instance = make_instance({kStudio, kPark});
    const Schedule schedule = make_schedule(2, {{0, 1}});
    const LocationFeePlan plan =
        plan_of(fees_of({fee(kStudio, kMax - 1), fee(kPark, 1)}), schedule, instance);
    EXPECT_EQ(plan.total, usd_money(kMax));
}

// ---- Determinism -------------------------------------------------------------------------------

TEST(LocationFees, TheResultDoesNotDependOnTheOrderTheFeesWereGiven) {
    // The same three fees, given forwards and backwards, price the same schedule identically:
    // charges, total and lines (ADR 0004).
    const ProblemInstance instance = make_instance({kStudio, kPark, kDocks});
    const Schedule schedule = make_schedule(3, {{0, 1}, {2}});
    std::vector<LocationFee> backwards = world_fees();
    backwards = {backwards[2], backwards[1], backwards[0]};

    const LocationFeePlan a = plan_of(fees_of(world_fees()), schedule, instance);
    const LocationFeePlan b = plan_of(fees_of(backwards), schedule, instance);
    ASSERT_EQ(a.charges.size(), b.charges.size());
    for (std::size_t i = 0; i < a.charges.size(); ++i) {
        expect_same_charge(a.charges[i], b.charges[i]);
    }
    EXPECT_EQ(a.total, b.total);
    EXPECT_EQ(a.breakdown.lines(), b.breakdown.lines());
    // Day 0: STUDIO 5000 + PARK 3200; day 1: DOCKS 2000 = 10200.
    EXPECT_EQ(a.total, usd_money(10200));
}
