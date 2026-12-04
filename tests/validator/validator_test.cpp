#include "cuecut/validator/validator.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "validator_fixture.hpp"

using cuecut::engine::AvailabilityParams;
using cuecut::engine::ConstraintSet;
using cuecut::engine::ConstraintType;
using cuecut::engine::DailyHourLimitParams;
using cuecut::engine::NoParams;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ResourceKind;
using cuecut::engine::Result;
using cuecut::engine::Schedule;
using cuecut::engine::StatusCode;
using cuecut::engine::Strength;
using cuecut::validator::Violation;
using namespace cuecut::testing::validator;

namespace {

// The violations, or a test failure and an empty list.
std::vector<Violation> run(const ProblemInstance& problem, const ConstraintSet& constraints,
                           const Schedule& schedule) {
    Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, constraints, schedule);
    EXPECT_TRUE(result.ok()) << result.status().to_string();
    return result.ok() ? std::move(result).value() : std::vector<Violation>{};
}

// "tag/scene" for each violation, in order: the part of an answer the tests calculate by hand.
std::vector<std::string> keys(const std::vector<Violation>& found) {
    std::vector<std::string> out;
    for (const Violation& v : found) {
        out.push_back(v.tag + "/" + v.scene_id);
    }
    return out;
}

bool mentions(const Violation& v, const std::string& text) {
    return v.explain.find(text) != std::string::npos;
}

using Keys = std::vector<std::string>;

// The text a user reads (M4-29) numbers days from 1: DayIdx 1 is "day 2". The comments in the
// tests below speak of day indices, as the fixture does.

}  // namespace

TEST(Validator, KnownGoodScheduleHasNoViolations) {
    const ProblemInstance problem = make_problem();
    const std::vector<Violation> found = run(problem, make_constraints(), known_good(problem));
    EXPECT_TRUE(found.empty()) << (found.empty() ? "" : found.front().explain);
}

TEST(Validator, AnEmptyConstraintSetOnACompleteScheduleHasNoViolations) {
    const ProblemInstance problem = make_problem();
    // SB is before SA here, which only the DEPS constraint would object to.
    const Schedule schedule =
        make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 0}, {kSC, 1}, {kSD, 2}});
    EXPECT_TRUE(run(problem, ConstraintSet{}, schedule).empty());
}

// SD (L1; A1 and A3) on day 1. Day 1: A1 and A3 are not available (both only on days 0 and 2),
// L1 is available, A3's contract starts on day 2 so day 1 is before it. A1 has no contract limit.
// So: AV-ACTOR twice (A1, then A3, the scene's actor order), AV-LOC never, CONTRACT once (A3).
TEST(Validator, ReportsEachUnavailableActorAndEachActorOutsideTheContract) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSA, 0}, {kSB, 0}, {kSE, 0}, {kSC, 1}, {kSD, 1}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{"AV-ACTOR/SD", "AV-ACTOR/SD", "CONTRACT/SD"}));
    ASSERT_EQ(found.size(), 3U);
    EXPECT_TRUE(mentions(found[0], "SD") && mentions(found[0], "day 2") && mentions(found[0], "A1"))
        << found[0].explain;
    EXPECT_TRUE(mentions(found[1], "A3")) << found[1].explain;
    EXPECT_TRUE(mentions(found[2], "A3") && mentions(found[2], "contract")) << found[2].explain;
}

// SE (L2; A2) on day 1: L2 is not available on day 1; A2 is available and inside the contract
// (stop day 1 is inclusive). Only AV-LOC.
TEST(Validator, ReportsAnUnavailableLocation) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSA, 0}, {kSB, 0}, {kSC, 1}, {kSE, 1}, {kSD, 2}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{"AV-LOC/SE"}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(mentions(found[0], "L2") && mentions(found[0], "day 2")) << found[0].explain;
}

// SC (L1; A2) on day 2: A2 is available every day but the contract stopped after day 1. Only
// CONTRACT: availability and contract are separate rules.
TEST(Validator, AnAvailableActorOutsideTheContractBreaksOnlyTheContract) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSA, 0}, {kSB, 0}, {kSE, 0}, {kSC, 2}, {kSD, 2}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{"CONTRACT/SC"}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(mentions(found[0], "A2") && mentions(found[0], "day 3")) << found[0].explain;
}

// Day 0: SB at slot 0, SA at slot 1. SB depends on SA and is not after it. Only DEPS, on SB.
TEST(Validator, ReportsADependencyShotLaterTheSameDay) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 0}, {kSC, 1}, {kSD, 2}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{"DEPS/SB"}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(mentions(found[0], "SB") && mentions(found[0], "SA") &&
                mentions(found[0], "before"))
        << found[0].explain;
}

// SA on day 2 (A1 and L1 are available then), SB on day 0: the dependency is on a later day.
TEST(Validator, ReportsADependencyShotOnALaterDay) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSB, 0}, {kSE, 0}, {kSC, 1}, {kSA, 2}, {kSD, 2}});
    EXPECT_EQ(keys(run(problem, make_constraints(), schedule)), (Keys{"DEPS/SB"}));
}

// SA on day 0 slot 0 and SB on day 0 slot 2, SE between them: other scenes may sit in between.
TEST(Validator, AllowsOtherScenesBetweenADependencyAndItsDependent) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSA, 0}, {kSE, 0}, {kSB, 0}, {kSC, 1}, {kSD, 2}});
    EXPECT_TRUE(run(problem, make_constraints(), schedule).empty());
}

TEST(Validator, ReportsAnUnplacedSceneAndNothingElseForIt) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSA, 0}, {kSB, 0}, {kSE, 0}, {kSD, 2}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{std::string(cuecut::validator::kUnplacedTag) + "/SC"}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_TRUE(mentions(found[0], "SC")) << found[0].explain;
}

// An unplaced predecessor is reported as unplaced, not also as a dependency breach.
TEST(Validator, AnUnplacedPredecessorIsNotAlsoADependencyBreach) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSB, 0}, {kSE, 0}, {kSC, 1}, {kSD, 2}});
    EXPECT_EQ(keys(run(problem, make_constraints(), schedule)),
              (Keys{std::string(cuecut::validator::kUnplacedTag) + "/SA"}));
}

TEST(Validator, AnEmptyScheduleReportsEverySceneUnplaced) {
    const ProblemInstance problem = make_problem();
    const std::string tag(cuecut::validator::kUnplacedTag);
    EXPECT_EQ(keys(run(problem, make_constraints(), make_schedule(problem, {}))),
              (Keys{tag + "/SA", tag + "/SB", tag + "/SC", tag + "/SD", tag + "/SE"}));
}

// Order: unplaced scenes first, then each constraint in set order (AV-ACTOR, AV-LOC, CONTRACT,
// DEPS), within one constraint by day and slot (availability, contract) or scene (dependencies).
// Here SC is unplaced; SD on day 1 breaks AV-ACTOR (A1, A3) and CONTRACT (A3); SE on day 1 breaks
// AV-LOC; SB is before SA on day 0, a DEPS breach.
TEST(Validator, ReturnsEveryViolationInAFixedOrder) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 1}, {kSD, 1}});
    const std::string unplaced(cuecut::validator::kUnplacedTag);
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    EXPECT_EQ(keys(found), (Keys{unplaced + "/SC", "AV-ACTOR/SD", "AV-ACTOR/SD", "AV-LOC/SE",
                                 "CONTRACT/SD", "DEPS/SB"}));
    EXPECT_EQ(run(problem, make_constraints(), schedule), found) << "same input, same answer";
}

// The order follows the constraint set, not the tags: the same schedule as above with the set
// reversed (DEPS, CONTRACT, AV-LOC, AV-ACTOR). Unplaced scenes are still first. The reversed set is
// not alphabetical, so a validator that sorted by tag would fail here.
TEST(Validator, ReportsConstraintsInTheOrderOfTheSet) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 1}, {kSD, 1}});
    ConstraintSet reversed;
    ASSERT_TRUE(
        reversed.add(make_spec(ConstraintType::Dependencies, "DEPS", Strength::Hard, NoParams{}))
            .ok());
    ASSERT_TRUE(
        reversed
            .add(make_spec(ConstraintType::ContractWindow, "CONTRACT", Strength::Hard, NoParams{}))
            .ok());
    ASSERT_TRUE(reversed
                    .add(make_spec(ConstraintType::Availability, "AV-LOC", Strength::Hard,
                                   AvailabilityParams{ResourceKind::Location}))
                    .ok());
    ASSERT_TRUE(reversed
                    .add(make_spec(ConstraintType::Availability, "AV-ACTOR", Strength::Hard,
                                   AvailabilityParams{ResourceKind::Actor}))
                    .ok());

    EXPECT_EQ(keys(run(problem, reversed, schedule)),
              (Keys{std::string(cuecut::validator::kUnplacedTag) + "/SC", "DEPS/SB", "CONTRACT/SD",
                    "AV-LOC/SE", "AV-ACTOR/SD", "AV-ACTOR/SD"}));
}

namespace {

// One day, one location, one actor, scenes P, Q and R (indices 0, 1, 2). R needs P and then Q.
constexpr const char* kTwoDependenciesJson = R"({
  "day_count": 1,
  "production_calendar": { "day_zero_weekday": "MONDAY", "weekly_hours": [ { "weekday": "MONDAY", "start_minute": 540, "end_minute": 780 } ] },
  "locations": [ { "id": "LX", "availability": [ { "start_day": 0, "end_day": 1 } ] } ],
  "actors": [ { "id": "AX", "availability": [ { "start_day": 0, "end_day": 1 } ] } ],
  "scenes": [
    { "id": "P", "location_id": "LX", "actor_ids": ["AX"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "Q", "location_id": "LX", "actor_ids": ["AX"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "R", "location_id": "LX", "actor_ids": ["AX"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "dependencies": ["P", "Q"] }
  ]
})";

// One day, one scene S (index 0): the smallest problem the validator can be asked about.
constexpr const char* kOneSceneJson = R"({
  "day_count": 1,
  "production_calendar": { "day_zero_weekday": "MONDAY", "weekly_hours": [ { "weekday": "MONDAY", "start_minute": 540, "end_minute": 780 } ] },
  "locations": [ { "id": "LX", "availability": [ { "start_day": 0, "end_day": 1 } ] } ],
  "actors": [ { "id": "AX", "availability": [ { "start_day": 0, "end_day": 1 } ] } ],
  "scenes": [
    { "id": "S", "location_id": "LX", "actor_ids": ["AX"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

ProblemInstance load(const char* json) {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

}  // namespace

// R (index 2) needs P (0) and Q (1). Day 0 in the order R, P, Q: both are after R, so R breaks the
// rule twice, once per dependency, in the order the dependencies are listed (P, then Q).
// Day 0 in the order P, R, Q: P is before R, only Q is after it, so one breach, naming Q.
TEST(Validator, ReportsEachBrokenDependencyOfOneScene) {
    const ProblemInstance problem = load(kTwoDependenciesJson);
    const cuecut::engine::SceneIdx p{0};
    const cuecut::engine::SceneIdx q{1};
    const cuecut::engine::SceneIdx r{2};

    const std::vector<Violation> both =
        run(problem, make_constraints(), make_schedule(problem, {{r, 0}, {p, 0}, {q, 0}}));
    ASSERT_EQ(keys(both), (Keys{"DEPS/R", "DEPS/R"}));
    EXPECT_EQ(both[0].explain,
              "Scene R is shot before scene P on day 1, but R needs P to be shot first.");
    EXPECT_EQ(both[1].explain,
              "Scene R is shot before scene Q on day 1, but R needs Q to be shot first.");

    const std::vector<Violation> one =
        run(problem, make_constraints(), make_schedule(problem, {{p, 0}, {r, 0}, {q, 0}}));
    ASSERT_EQ(keys(one), (Keys{"DEPS/R"}));
    EXPECT_EQ(one[0].explain,
              "Scene R is shot before scene Q on day 1, but R needs Q to be shot first.");

    EXPECT_TRUE(
        run(problem, make_constraints(), make_schedule(problem, {{p, 0}, {q, 0}, {r, 0}})).empty());
}

// One element: the single scene is fine when placed, and is the one unplaced scene when not.
TEST(Validator, ASingleSceneIsValidWhenPlacedAndUnplacedWhenNot) {
    const ProblemInstance problem = load(kOneSceneJson);
    const cuecut::engine::SceneIdx only{0};
    EXPECT_TRUE(run(problem, make_constraints(), make_schedule(problem, {{only, 0}})).empty());
    EXPECT_EQ(keys(run(problem, make_constraints(), make_schedule(problem, {}))),
              (Keys{std::string(cuecut::validator::kUnplacedTag) + "/S"}));
}

TEST(Validator, EveryViolationHasATagASceneIdAndAnExplanation) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 1}, {kSD, 1}});
    for (const Violation& v : run(problem, make_constraints(), schedule)) {
        EXPECT_FALSE(v.tag.empty());
        EXPECT_FALSE(v.scene_id.empty());
        EXPECT_FALSE(v.explain.empty());
    }
}

TEST(Validator, SoftConstraintsAreNotChecked) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set = make_constraints();
    ASSERT_TRUE(
        set.add(make_spec(ConstraintType::Overtime, "OT", Strength::Soft, NoParams{}, 5)).ok());
    EXPECT_TRUE(run(problem, set, known_good(problem)).empty());
}

// A hard constraint the validator cannot check is an error, never one that is left out.
TEST(Validator, RefusesAHardConstraintItCannotCheck) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set;
    ASSERT_TRUE(
        set.add(make_spec(ConstraintType::FixedDateAndLocks, "HOURS", Strength::Hard, NoParams{}))
            .ok());
    const Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, set, known_good(problem));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(result.status().to_string().find("HOURS"), std::string::npos)
        << result.status().to_string();
}

TEST(Validator, RefusesCrewAvailabilityBecauseItHasNoData) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set;
    ASSERT_TRUE(set.add(make_spec(ConstraintType::Availability, "AV-CREW", Strength::Hard,
                                  AvailabilityParams{ResourceKind::Crew}))
                    .ok());
    const Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, set, known_good(problem));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

// The tag of the built-in completeness check is reserved, so a violation's tag is never ambiguous.
TEST(Validator, RefusesAConstraintTagThatIsReserved) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set;
    ASSERT_TRUE(
        set.add(make_spec(ConstraintType::Dependencies,
                          std::string(cuecut::validator::kUnplacedTag), Strength::Hard, NoParams{}))
            .ok());
    const Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, set, known_good(problem));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(Validator, RefusesAScheduleThatIsNotThisProblems) {
    const ProblemInstance problem = make_problem();
    Result<Schedule> other = Schedule::create(problem.day_count() + 1, problem.scene_count());
    ASSERT_TRUE(other.ok());
    const Result<std::vector<Violation>> wrong_days =
        cuecut::validator::validate(problem, make_constraints(), other.value());
    ASSERT_FALSE(wrong_days.ok());
    EXPECT_EQ(wrong_days.status().code(), StatusCode::InvalidArgument);

    Result<Schedule> fewer = Schedule::create(problem.day_count(), problem.scene_count() - 1);
    ASSERT_TRUE(fewer.ok());
    const Result<std::vector<Violation>> wrong_scenes =
        cuecut::validator::validate(problem, make_constraints(), fewer.value());
    ASSERT_FALSE(wrong_scenes.ok());
    EXPECT_EQ(wrong_scenes.status().code(), StatusCode::InvalidArgument);
}

// Equipment has no data in the instance, as crew has: refused, never skipped.
TEST(Validator, RefusesEquipmentAvailabilityBecauseItHasNoData) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set;
    ASSERT_TRUE(set.add(make_spec(ConstraintType::Availability, "AV-EQUIP", Strength::Hard,
                                  AvailabilityParams{ResourceKind::Equipment}))
                    .ok());
    const Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, set, known_good(problem));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(result.status().to_string().find("AV-EQUIP"), std::string::npos)
        << result.status().to_string();
}

// "Reserved" applies to every constraint tag, soft ones too (docs/specs/validator.md).
TEST(Validator, RefusesAReservedTagOnASoftConstraintToo) {
    const ProblemInstance problem = make_problem();
    ConstraintSet set;
    ASSERT_TRUE(set.add(make_spec(ConstraintType::Overtime, "cuecut:overtime", Strength::Soft,
                                  NoParams{}, 5))
                    .ok());
    const Result<std::vector<Violation>> result =
        cuecut::validator::validate(problem, set, known_good(problem));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

// The words a user reads, for every kind of violation the validator reports (M4-29). Same schedule
// and order as ReturnsEveryViolationInAFixedOrder: SB, SA on day index 0, SE, SD on day index 1,
// SC unplaced. Day index 1 is "day 2"; day index 0 is "day 1". The wording itself is pinned in
// explain_test.cpp; this test pins what the validator passes to it: which scene, which day, which
// actor or location.
TEST(Validator, ExplainsEachViolationInPlainLanguage) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule = make_schedule(problem, {{kSB, 0}, {kSA, 0}, {kSE, 1}, {kSD, 1}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);

    std::vector<std::string> text;
    for (const Violation& v : found) {
        text.push_back(v.explain);
    }
    EXPECT_EQ(text, (std::vector<std::string>{
                        "Scene SC is not scheduled on any day.",
                        "Scene SD is on day 2, but actor A1 is not available that day.",
                        "Scene SD is on day 2, but actor A3 is not available that day.",
                        "Scene SE is on day 2, but location L2 is not available that day.",
                        "Scene SD is on day 2, but actor A3 is not under contract that day.",
                        "Scene SB is shot before scene SA on day 1, but SB needs SA to be shot "
                        "first."}));
}

// SA on day index 2 and SB on day index 0: SB is "day 1", SA is "day 3".
TEST(Validator, ExplainsADependencyOnALaterDayWithBothDays) {
    const ProblemInstance problem = make_problem();
    const Schedule schedule =
        make_schedule(problem, {{kSB, 0}, {kSE, 0}, {kSC, 1}, {kSA, 2}, {kSD, 2}});
    const std::vector<Violation> found = run(problem, make_constraints(), schedule);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].explain,
              "Scene SB is on day 1, but it needs scene SA to be shot first, and SA is not shot "
              "until day 3.");
}

// ---- DailyHourLimit
// ------------------------------------------------------------------------------
//
// The same calendar and scenes the evaluator tests use, written out again so this check is tested
// on its own. Day 0 is a Monday; Mon-Wed work 540..1020; one meal (starts 720..780, 60 minutes);
// overtime limit 60; buffers: setup 10 (for a location that states none), transition 5. Day 3 is an
// exceptional 540..720 (no lunch fits); day 4 is not worked. Days 0..2: capacity 420, meals 60, so
// the most a day allows is 420 + 60 + 60 = 540. Day 3: capacity 180, meals 0, allows 180 + 60 =
// 240.
//   L1 states setup 20; L2 states 0; L3 states none (so 10).
//   E1 L1 200   E2 L1 100   E3 L3 140   O3 L3 141   K1 L2 240   K2 L2 241   J1 L2 460   J2 L2 461
namespace {

constexpr cuecut::engine::SceneIdx kE1{0};
constexpr cuecut::engine::SceneIdx kE2{1};
constexpr cuecut::engine::SceneIdx kE3{2};
constexpr cuecut::engine::SceneIdx kO3{3};
constexpr cuecut::engine::SceneIdx kK1{4};
constexpr cuecut::engine::SceneIdx kK2{5};
constexpr cuecut::engine::SceneIdx kJ1{6};
constexpr cuecut::engine::SceneIdx kJ2{7};

std::string limit_scene(const std::string& id, const std::string& location, int minutes) {
    return R"({ "id": ")" + id + R"(", "location_id": ")" + location +
           R"(", "actor_ids": ["A1"], "page_eighths": 8, "interior_exterior": "INTERIOR",)"
           R"( "day_night": "DAY", "duration_minutes": )" +
           std::to_string(minutes) + R"(, "priority": 1 })";
}

ProblemInstance limit_problem(const std::string& cap = "") {
    return load((
                    R"({
  "day_count": 5,
  "production_calendar": {
    "day_zero_weekday": "MONDAY",
    "weekly_hours": [
      { "weekday": "MONDAY", "start_minute": 540, "end_minute": 1020 },
      { "weekday": "TUESDAY", "start_minute": 540, "end_minute": 1020 },
      { "weekday": "WEDNESDAY", "start_minute": 540, "end_minute": 1020 }
    ],
    "exceptional_working_days": [ { "day": 3, "start_minute": 540, "end_minute": 720 } ],
    "meal_breaks": [ { "earliest_start_minute": 720, "latest_start_minute": 780, "length_minutes": 60 } ],
    "overtime_limit_minutes": 60,
    "buffers": { "setup_minutes": 10, "transition_minutes": 5 })" +
                    cap + R"(
  },
  "locations": [
    { "id": "L1", "setup_minutes": 20, "availability": [ { "start_day": 0, "end_day": 5 } ] },
    { "id": "L2", "setup_minutes": 0, "availability": [ { "start_day": 0, "end_day": 5 } ] },
    { "id": "L3", "availability": [ { "start_day": 0, "end_day": 5 } ] }
  ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 5 } ] } ],
  "scenes": [ )" + limit_scene("E1", "L1", 200) +
                    ", " + limit_scene("E2", "L1", 100) + ", " + limit_scene("E3", "L3", 140) +
                    ", " + limit_scene("O3", "L3", 141) + ", " + limit_scene("K1", "L2", 240) +
                    ", " + limit_scene("K2", "L2", 241) + ", " + limit_scene("J1", "L2", 460) +
                    ", " + limit_scene("J2", "L2", 461) + R"( ]
})")
                    .c_str());
}

// Only the DailyHourLimit violations of a schedule, so scenes the case leaves unplaced do not show.
std::vector<Violation> limit_violations(const ProblemInstance& problem, const Schedule& schedule) {
    ConstraintSet set;
    EXPECT_TRUE(set.add(make_spec(ConstraintType::DailyHourLimit, "HOURS", Strength::Hard,
                                  DailyHourLimitParams{1440, 0}))
                    .ok());
    std::vector<Violation> out;
    for (const Violation& v : run(problem, set, schedule)) {
        if (v.tag == "HOURS") {
            out.push_back(v);
        }
    }
    return out;
}

}  // namespace

TEST(ValidatorDailyHourLimit, ExactlyAtTheLimitIsLegal) {
    const ProblemInstance p = limit_problem();
    // E1, E2, E3: durations 440; setup 20 (L1 visit) + 0 (E2 same location) + 10 (L3 default) = 30;
    // transitions 2 x 5 = 10; meals 60: 540 = the most the day allows.
    EXPECT_TRUE(limit_violations(p, make_schedule(p, {{kE1, 0}, {kE2, 0}, {kE3, 0}})).empty());
}

TEST(ValidatorDailyHourLimit, OneMinuteOverIsReportedOnTheSceneThatCrossesTheLimit) {
    const ProblemInstance p = limit_problem();
    // O3 lasts 141: 441 + 30 + 10 + 60 = 541 > 540. Running total from the meals: 60; E1 +200 +20 =
    // 280; E2 +5 +100 = 385; O3 +5 +141 +10 = 541 > 540, so O3 is the scene that crosses.
    const std::vector<Violation> found =
        limit_violations(p, make_schedule(p, {{kE1, 0}, {kE2, 0}, {kO3, 0}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "O3");
    EXPECT_EQ(found[0].tag, "HOURS");
    EXPECT_EQ(found[0].explain,
              "Scene O3 is on day 1, and with it the day's work takes 541 minutes, but at most 540 "
              "minutes are allowed.");
}

TEST(ValidatorDailyHourLimit, ReturningToALocationPaysItsSetupAgain) {
    const ProblemInstance p = limit_problem();
    // E1, E3, E2: setup 20 + 10 + 20 = 50; durations 440, transitions 10, meals 60 = 560. Running
    // total: 60; E1 280; E3 +5 +140 +10 = 435; E2 +5 +100 +20 = 560 > 540: the scene is E2.
    const std::vector<Violation> found =
        limit_violations(p, make_schedule(p, {{kE1, 0}, {kE3, 0}, {kE2, 0}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "E2");
    EXPECT_NE(found[0].explain.find("560 minutes"), std::string::npos) << found[0].explain;
}

TEST(ValidatorDailyHourLimit, AShortDayWithoutLunchAllowsOnly240) {
    const ProblemInstance p = limit_problem();
    // Day 3: capacity 180, no meal, allowed 180 + 60 = 240. K1 (240, setup 0) = 240: legal.
    EXPECT_TRUE(limit_violations(p, make_schedule(p, {{kK1, 3}})).empty());
    // K2 (241) = 241 > 240.
    EXPECT_EQ(limit_violations(p, make_schedule(p, {{kK2, 3}})).size(), 1U);
}

TEST(ValidatorDailyHourLimit, TheDailyCapShortensTheDay) {
    // Cap 400: capacity 400, allowed 400 + 60 + 60 = 520. J1 (460, setup 0, meals 60) = 520: legal.
    const ProblemInstance capped = limit_problem(R"(, "max_daily_working_minutes": 400)");
    EXPECT_TRUE(limit_violations(capped, make_schedule(capped, {{kJ1, 0}})).empty());
    // J2 (461) = 521 > 520.
    EXPECT_EQ(limit_violations(capped, make_schedule(capped, {{kJ2, 0}})).size(), 1U);
    // No cap: allowed 540, so J2 (521) is legal.
    const ProblemInstance open = limit_problem();
    EXPECT_TRUE(limit_violations(open, make_schedule(open, {{kJ2, 0}})).empty());
}

TEST(ValidatorDailyHourLimit, ADayTheCalendarDoesNotWorkIsOneViolationOnItsFirstScene) {
    const ProblemInstance p = limit_problem();
    // Day 4 is a Friday with no hours. Two scenes: one violation, on the first.
    const std::vector<Violation> found =
        limit_violations(p, make_schedule(p, {{kK1, 4}, {kE1, 4}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "K1");
    EXPECT_EQ(found[0].explain, "Scene K1 is on day 5, but the company does not work that day.");
}

TEST(ValidatorDailyHourLimit, EachDayIsReportedOnItsOwnInDayOrder) {
    const ProblemInstance p = limit_problem();
    // Day 1: K2 alone is fine (241 <= 540). Day 0: E1, E2, O3 over (541). Day 2: J2 alone 521 <=
    // 540.
    const std::vector<Violation> found =
        limit_violations(p, make_schedule(p, {{kE1, 0}, {kE2, 0}, {kO3, 0}, {kK2, 1}, {kJ2, 2}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "O3");
}

TEST(ValidatorDailyHourLimit, TheSpecsOwnFiguresAreNotReadTheCalendarDefinesTheLimit) {
    const ProblemInstance p = limit_problem();
    ConstraintSet set;
    ASSERT_TRUE(set.add(make_spec(ConstraintType::DailyHourLimit, "HOURS", Strength::Hard,
                                  DailyHourLimitParams{1, 0}))
                    .ok());
    const Schedule s = make_schedule(p, {{kE1, 0}, {kE2, 0}, {kE3, 0}});
    for (const Violation& v : run(p, set, s)) {
        EXPECT_NE(v.tag, "HOURS") << v.explain;
    }
}

// ---- Turnaround
// ----------------------------------------------------------------------------------
//
// Four days, the calendar's minimum turnaround 660, three actors, written out again so this check
// is tested on its own. A1: X, Y, Z, W.  A2: W, V.  Gap = (later day - earlier day) x 1440 + call -
// wrap, with the call the earliest start and the wrap the latest end among the actor's scenes of a
// day, between consecutive working days of the actor.
namespace {

constexpr cuecut::engine::SceneIdx kTX{0};
constexpr cuecut::engine::SceneIdx kTY{1};
constexpr cuecut::engine::SceneIdx kTZ{2};
constexpr cuecut::engine::SceneIdx kTW{3};
constexpr cuecut::engine::SceneIdx kTV{4};

std::string turn_scene(const std::string& id, const std::string& actors) {
    return R"({ "id": ")" + id + R"(", "location_id": "L1", "actor_ids": [)" + actors +
           R"(], "page_eighths": 8, "interior_exterior": "INTERIOR", "day_night": "DAY",)"
           R"( "duration_minutes": 60, "priority": 1 })";
}

ProblemInstance turn_problem(int minimum = 660) {
    return load((R"({ "day_count": 4, "production_calendar": { "day_zero_weekday": "MONDAY",)"
                 R"( "min_turnaround_minutes": )" +
                 std::to_string(minimum) + R"( },
  "locations": [ { "id": "L1", "availability": [ { "start_day": 0, "end_day": 4 } ] } ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 4 } ] },
              { "id": "A2", "availability": [ { "start_day": 0, "end_day": 4 } ] } ],
  "scenes": [ )" +
                 turn_scene("X", R"("A1")") + ", " + turn_scene("Y", R"("A1")") + ", " +
                 turn_scene("Z", R"("A1")") + ", " + turn_scene("W", R"("A1", "A2")") + ", " +
                 turn_scene("V", R"("A2")") + R"( ]
})")
                    .c_str());
}

struct TurnSlot {
    cuecut::engine::SceneIdx scene;
    int day;
    int start;
    int end;
};

Schedule turn_schedule(const ProblemInstance& p, const std::vector<TurnSlot>& placed) {
    Result<Schedule> created = Schedule::create(p.day_count(), p.scene_count());
    EXPECT_TRUE(created.ok());
    Schedule schedule = std::move(created).value();
    for (const TurnSlot& t : placed) {
        const auto position =
            static_cast<std::int32_t>(schedule.slots_of(cuecut::engine::DayIdx{t.day}).size());
        EXPECT_TRUE(schedule
                        .add_scene(cuecut::engine::DayIdx{t.day}, position,
                                   cuecut::engine::Slot{t.scene, t.start, t.end, false})
                        .ok());
    }
    return schedule;
}

// Only the Turnaround violations, so scenes the case leaves unplaced do not show.
std::vector<Violation> turn_violations(const ProblemInstance& p, const Schedule& schedule) {
    ConstraintSet set;
    EXPECT_TRUE(set.add(make_spec(ConstraintType::Turnaround, "REST", Strength::Hard,
                                  cuecut::engine::TurnaroundParams{1}))
                    .ok());
    std::vector<Violation> out;
    for (const Violation& v : run(p, set, schedule)) {
        if (v.tag == "REST") {
            out.push_back(v);
        }
    }
    return out;
}

}  // namespace

TEST(ValidatorTurnaround, AGapExactlyEqualToTheMinimumIsLegal) {
    const ProblemInstance p = turn_problem();
    // X wraps day 0 at 1320, Y calls day 1 at 540: 1440 + 540 - 1320 = 660 = the minimum.
    EXPECT_TRUE(
        turn_violations(p, turn_schedule(p, {{kTX, 0, 1260, 1320}, {kTY, 1, 540, 600}})).empty());
}

TEST(ValidatorTurnaround, AGapOneMinuteUnderIsReportedOnTheSceneThatHoldsTheCall) {
    const ProblemInstance p = turn_problem();
    // Y calls at 539: 1440 + 539 - 1320 = 659 < 660.
    const std::vector<Violation> found =
        turn_violations(p, turn_schedule(p, {{kTX, 0, 1260, 1320}, {kTY, 1, 539, 599}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].tag, "REST");
    EXPECT_EQ(found[0].scene_id, "Y");
    EXPECT_EQ(found[0].explain,
              "Scene Y is on day 2, but actor A1 wraps on day 1 and has only 659 minutes of rest "
              "before this call, and at least 660 minutes are required.");
}

TEST(ValidatorTurnaround, AMinimumOfZeroMeansNoRule) {
    const ProblemInstance p = turn_problem(0);
    EXPECT_TRUE(
        turn_violations(p, turn_schedule(p, {{kTX, 0, 1380, 1439}, {kTY, 1, 0, 60}})).empty());
}

TEST(ValidatorTurnaround, TheWrapIsTheLatestEndAndTheCallTheEarliestStart) {
    const ProblemInstance p = turn_problem();
    // Day 0: X 540-600 then Z 1260-1320, wrap 1320. Day 1: Y 600-660 then W 539-599, call 539.
    // Gap 1440 + 539 - 1320 = 659 < 660: one violation, on W (the earliest call, not the first
    // slot).
    const std::vector<Violation> found = turn_violations(
        p,
        turn_schedule(
            p, {{kTX, 0, 540, 600}, {kTZ, 0, 1260, 1320}, {kTY, 1, 600, 660}, {kTW, 1, 539, 599}}));
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "W");
}

TEST(ValidatorTurnaround, OnlyConsecutiveWorkingDaysOfAnActorAreCompared) {
    const ProblemInstance p = turn_problem();
    // X wraps day 0 at 1380; Y calls day 2 at 0: 2 x 1440 + 0 - 1380 = 1500 >= 660. Day 1 is empty.
    EXPECT_TRUE(
        turn_violations(p, turn_schedule(p, {{kTX, 0, 1320, 1380}, {kTY, 2, 0, 60}})).empty());
    // Two different actors are never compared: X is A1's, V is A2's.
    EXPECT_TRUE(
        turn_violations(p, turn_schedule(p, {{kTX, 0, 1320, 1380}, {kTV, 1, 0, 60}})).empty());
}

TEST(ValidatorTurnaround, EveryActorOfASceneIsReportedInActorOrder) {
    const ProblemInstance p = turn_problem();
    // A1 wraps X and A2 wraps V on day 0 at 1320; W (A1 and A2) calls on day 1 at 539: both 659.
    const std::vector<Violation> found = turn_violations(
        p, turn_schedule(p, {{kTX, 0, 1260, 1320}, {kTV, 0, 1260, 1320}, {kTW, 1, 539, 599}}));
    ASSERT_EQ(found.size(), 2U);
    EXPECT_NE(found[0].explain.find("actor A1"), std::string::npos) << found[0].explain;
    EXPECT_NE(found[1].explain.find("actor A2"), std::string::npos) << found[1].explain;
    EXPECT_EQ(found[0].scene_id, "W");
    EXPECT_EQ(found[1].scene_id, "W");
}

TEST(ValidatorTurnaround, EachShortPairIsOneViolationInDayOrder) {
    const ProblemInstance p = turn_problem();
    // A1: X wraps day 0 at 1380, Y runs day 1 540-1380, Z calls day 2 at 540.
    // Day 0 to 1: 1440 + 540 - 1380 = 600 < 660. Day 1 to 2: 1440 + 540 - 1380 = 600 < 660.
    const std::vector<Violation> found = turn_violations(
        p, turn_schedule(p, {{kTX, 0, 1320, 1380}, {kTY, 1, 540, 1380}, {kTZ, 2, 540, 600}}));
    ASSERT_EQ(found.size(), 2U);
    EXPECT_EQ(found[0].scene_id, "Y");
    EXPECT_EQ(found[1].scene_id, "Z");
}

// ---- DaylightWindow
// ----------------------------------------------------------------------------
//
// make_daylight_problem() (validator_fixture.hpp): sunrise 360 and sunset 1200 on days 0 and 1, no
// data on day 2. Windows (start >= from, end <= to, both inclusive):
//   P  rule {30, 60}    [390, 1140] on days 0 and 1
//   Q  location {15,15} [375, 1185]
//   R  own {0, 0} and the location's {15, 15}: [360, 1200] and [375, 1185]
//   N  no rule          any time, any day
//   Z  rule {600, 600}  from 960 to 600: no time at all
// Minutes read as clock times: 360 = 06:00, 374 = 06:14, 375 = 06:15, 389 = 06:29, 390 = 06:30,
// 449 = 07:29, 1081 = 18:01, 1140 = 19:00, 1141 = 19:01, 1185 = 19:45, 1200 = 20:00. DayIdx 0 is
// "day 1".
namespace {

std::vector<Violation> run_daylight(const std::vector<PlacedAt>& placed) {
    const ProblemInstance problem = make_daylight_problem();
    return run(problem, make_daylight_constraints(), make_timed_schedule(problem, placed));
}

// Scenes the tests are not about, placed so that nothing else is unplaced: N anywhere, and the
// others on the data-free day 2... which would break them, so the tests place every scene that has
// a rule themselves and use this only for N.
std::vector<PlacedAt> with_n(std::vector<PlacedAt> placed) {
    placed.push_back({kDayN, 2, 0, 60});
    return placed;
}

}  // namespace

TEST(ValidatorDaylight, SlotsExactlyOnTheLimitsAreLegal) {
    // P [390, 450): starts at 360 + 30. Q [1125, 1185): ends at 1200 - 15. R [375, 435): starts at
    // the location's limit. Z has no legal slot, so it is left unplaced and only N, P, Q, R are
    // judged here; the unplaced Z is reported by the completeness check, not by DAYLIGHT.
    const std::vector<Violation> found =
        run_daylight(with_n({{kDayP, 0, 390, 450}, {kDayQ, 1, 1125, 1185}, {kDayR, 0, 375, 435}}));
    EXPECT_EQ(keys(found), (Keys{"cuecut:unplaced/Z"}));
}

TEST(ValidatorDaylight, ASceneOneMinuteBeforeItsWindowIsReported) {
    // P [389, 449) starts at 06:29, one minute before 06:30.
    const std::vector<Violation> found = run_daylight(with_n({{kDayP, 0, 389, 449}}));
    ASSERT_EQ(keys(found).size(), 4U);  // Q, R, Z unplaced; then P
    ASSERT_EQ(found.back().tag, "DAYLIGHT");
    EXPECT_EQ(found.back().scene_id, "P");
    EXPECT_EQ(found.back().explain,
              "Scene P is on day 1 from 06:29 to 07:29, but its daylight rule allows it only from "
              "06:30 to 19:00.");
}

TEST(ValidatorDaylight, ASceneOneMinuteAfterItsWindowIsReported) {
    // P [1081, 1141) ends at 19:01, one minute after 19:00.
    const std::vector<Violation> found = run_daylight(with_n({{kDayP, 1, 1081, 1141}}));
    ASSERT_EQ(found.back().tag, "DAYLIGHT");
    EXPECT_EQ(found.back().explain,
              "Scene P is on day 2 from 18:01 to 19:01, but its daylight rule allows it only from "
              "06:30 to 19:00.");
}

TEST(ValidatorDaylight, ALocationsRuleAppliesToItsScenes) {
    // Q [374, 434) starts at 06:14; the location allows 06:15 (360 + 15) to 19:45 (1200 - 15).
    const std::vector<Violation> found = run_daylight(with_n({{kDayQ, 0, 374, 434}}));
    ASSERT_EQ(found.back().tag, "DAYLIGHT");
    EXPECT_EQ(found.back().scene_id, "Q");
    EXPECT_EQ(found.back().explain,
              "Scene Q is on day 1 from 06:14 to 07:14, but the daylight rule of location L2 "
              "allows it only from 06:15 to 19:45.");
}

TEST(ValidatorDaylight, EachBrokenRuleIsReportedOnceOwnRuleFirst) {
    // R [350, 410) is early for its own rule (06:00) and for the location's (06:15).
    const std::vector<Violation> found = run_daylight(with_n({{kDayR, 0, 350, 410}}));
    ASSERT_GE(found.size(), 2U);
    const Violation& own = found[found.size() - 2];
    const Violation& location = found[found.size() - 1];
    EXPECT_EQ(own.explain,
              "Scene R is on day 1 from 05:50 to 06:50, but its daylight rule allows it only from "
              "06:00 to 20:00.");
    EXPECT_EQ(location.explain,
              "Scene R is on day 1 from 05:50 to 06:50, but the daylight rule of location L2 "
              "allows it only from 06:15 to 19:45.");
    EXPECT_EQ(own.tag, "DAYLIGHT");
    EXPECT_EQ(location.tag, "DAYLIGHT");
}

TEST(ValidatorDaylight, OnlyTheRuleThatIsBrokenIsReported) {
    // R [360, 420): fine for its own rule (>= 360), early for the location's (< 375).
    const std::vector<Violation> found = run_daylight(with_n({{kDayR, 0, 360, 420}}));
    ASSERT_EQ(found.back().tag, "DAYLIGHT");
    EXPECT_NE(found.back().explain.find("the daylight rule of location L2"), std::string::npos);
    const std::size_t daylight = static_cast<std::size_t>(std::count_if(
        found.begin(), found.end(), [](const Violation& v) { return v.tag == "DAYLIGHT"; }));
    EXPECT_EQ(daylight, 1U);
}

TEST(ValidatorDaylight, ADayWithNoDataIsOneViolationWhateverTheNumberOfRules) {
    // R on day 2 has two rules and day 2 has no sunrise or sunset: one violation, not two. P on the
    // same day too. N on day 2 has no rule and is fine.
    const std::vector<Violation> found =
        run_daylight({{kDayR, 2, 600, 660}, {kDayP, 2, 700, 760}, {kDayN, 2, 800, 860}});
    std::vector<Violation> daylight;
    for (const Violation& v : found) {
        if (v.tag == "DAYLIGHT") {
            daylight.push_back(v);
        }
    }
    ASSERT_EQ(daylight.size(), 2U);
    EXPECT_EQ(daylight[0].scene_id, "R");
    EXPECT_EQ(daylight[1].scene_id, "P");
    EXPECT_EQ(daylight[0].explain,
              "Scene R is on day 3 and has a daylight rule, but the calendar has no sunrise and "
              "sunset for that day.");
}

TEST(ValidatorDaylight, ARuleThatLeavesNoTimeIsAlwaysReported) {
    // Z: from 360 + 600 = 960 to 1200 - 600 = 600.
    const std::vector<Violation> found = run_daylight({{kDayZ, 0, 600, 660}});
    ASSERT_EQ(found.back().tag, "DAYLIGHT");
    EXPECT_EQ(found.back().scene_id, "Z");
    EXPECT_EQ(found.back().explain,
              "Scene Z is on day 1 from 10:00 to 11:00, but its daylight rule leaves no time that "
              "day.");
}

TEST(ValidatorDaylight, ViolationsComeDayByDayAndSlotBySlot) {
    // Day 0 holds Q (breaks) then P (breaks); day 1 holds R (breaks its own rule at the late end).
    // Order: unplaced scenes first (N, Z), then day 0 in running order, then day 1.
    const std::vector<Violation> found =
        run_daylight({{kDayQ, 0, 100, 160}, {kDayP, 0, 100, 160}, {kDayR, 1, 1160, 1220}});
    EXPECT_EQ(keys(found), (Keys{"cuecut:unplaced/N", "cuecut:unplaced/Z", "DAYLIGHT/Q",
                                 "DAYLIGHT/P", "DAYLIGHT/R", "DAYLIGHT/R"}));
}

TEST(ValidatorDaylight, ASceneWithNoRuleIsNeverReported) {
    const std::vector<Violation> found = run_daylight({{kDayN, 2, 0, 1}});
    EXPECT_EQ(keys(found), (Keys{"cuecut:unplaced/P", "cuecut:unplaced/Q", "cuecut:unplaced/R",
                                 "cuecut:unplaced/Z"}));
}

TEST(ValidatorDaylight, TheStandardSetHoldsForTheKnownGoodSchedule) {
    const ProblemInstance problem = make_problem();
    EXPECT_TRUE(run(problem, make_constraints(), known_good(problem)).empty());
}

// ---- PermitRestrictions
// ----------------------------------------------------------------------------
//
// make_permit_problem() (validator_fixture.hpp). A slot is legal when its day is permitted (or the
// location has no dates) and it lies inside one permitted window (or there are none); windows that
// touch are one window.
//   PA at L1  no permit
//   PB at L2  dates {0, 2}; windows 480..1020 (480..720 and 720..1020 joined) and 1080..1200
//   PC at L3  any day; window 600..900
// Minutes as clock times: 480 = 08:00, 599 = 09:59, 600 = 10:00, 840 = 14:00, 900 = 15:00,
// 1000 = 16:40, 1020 = 17:00, 1080 = 18:00, 1100 = 18:20, 1200 = 20:00. DayIdx 0 is "day 1".
namespace {

// Only the PERMIT violations: the other scenes are left unplaced, which is not what these tests
// are about.
std::vector<Violation> run_permit(const std::vector<PlacedAt>& placed) {
    const ProblemInstance problem = make_permit_problem();
    std::vector<Violation> out;
    for (const Violation& v :
         run(problem, make_permit_constraints(), make_timed_schedule(problem, placed))) {
        if (v.tag == "PERMIT") {
            out.push_back(v);
        }
    }
    return out;
}

}  // namespace

TEST(ValidatorPermit, SlotsExactlyOnTheLimitsAreLegal) {
    // PB day 0 [1140, 1200) ends at the last window's end; PB day 2 [480, 540) starts at the first
    // window's start; PC [600, 660) starts and [840, 900) ends exactly on its window.
    EXPECT_TRUE(run_permit({{kPermB, 0, 1140, 1200}}).empty());
    EXPECT_TRUE(run_permit({{kPermB, 2, 480, 540}}).empty());
    EXPECT_TRUE(run_permit({{kPermC, 0, 600, 660}}).empty());
    EXPECT_TRUE(run_permit({{kPermC, 1, 840, 900}}).empty());
}

TEST(ValidatorPermit, ALocationWithNoPermitIsNeverReported) {
    EXPECT_TRUE(run_permit({{kPermA, 1, 0, 1440}}).empty());
}

TEST(ValidatorPermit, AStartOneMinuteBeforeTheWindowIsReported) {
    const std::vector<Violation> found = run_permit({{kPermC, 0, 599, 659}});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].scene_id, "PC");
    EXPECT_EQ(found[0].explain,
              "Scene PC is on day 1 from 09:59 to 10:59, but the permit for location L3 allows "
              "shooting only from 10:00 to 15:00.");
}

TEST(ValidatorPermit, AnEndOneMinuteAfterTheWindowIsReported) {
    const std::vector<Violation> found = run_permit({{kPermC, 0, 841, 901}});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].explain,
              "Scene PC is on day 1 from 14:01 to 15:01, but the permit for location L3 allows "
              "shooting only from 10:00 to 15:00.");
}

TEST(ValidatorPermit, AnUnpermittedDayIsReportedWhateverTheHour) {
    // PB on day 1: the permitted dates are days 0 and 2. 480..540 is inside the hours.
    const std::vector<Violation> found = run_permit({{kPermB, 1, 480, 540}});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].explain,
              "Scene PB is on day 2, but the permit for location L2 does not allow shooting that "
              "day.");
}

TEST(ValidatorPermit, ADayAndAnHourBothWrongIsOneViolationNamingTheDay) {
    // PB on day 1 at 400..460: wrong day and before the first window.
    const std::vector<Violation> found = run_permit({{kPermB, 1, 400, 460}});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_NE(found[0].explain.find("does not allow shooting that day"), std::string::npos);
}

TEST(ValidatorPermit, TouchingWindowsAreOneWindow) {
    // 700..760 crosses 720, where the windows 480..720 and 720..1020 meet: legal.
    EXPECT_TRUE(run_permit({{kPermB, 0, 700, 760}}).empty());
}

TEST(ValidatorPermit, ASlotAcrossAGapBetweenWindowsIsReportedWithTheJoinedWindows) {
    // 1000..1100 (16:40 to 18:20) spans the gap 1020..1080. The allowed hours are listed with the
    // touching windows joined: 08:00 to 17:00 and 18:00 to 20:00.
    const std::vector<Violation> found = run_permit({{kPermB, 0, 1000, 1100}});
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found[0].explain,
              "Scene PB is on day 1 from 16:40 to 18:20, but the permit for location L2 allows "
              "shooting only from 08:00 to 17:00 and from 18:00 to 20:00.");
}

TEST(ValidatorPermit, ViolationsComeDayByDayAndSlotBySlot) {
    // Day 0 holds PC (breaks: 100..160 is before 600) then PA (never breaks); day 2 holds PB
    // (breaks: 100..160 is before 480). Order: day by day, then slot by slot.
    const std::vector<Violation> found =
        run_permit({{kPermC, 0, 100, 160}, {kPermA, 0, 200, 260}, {kPermB, 2, 100, 160}});
    EXPECT_EQ(keys(found), (Keys{"PERMIT/PC", "PERMIT/PB"}));
}
