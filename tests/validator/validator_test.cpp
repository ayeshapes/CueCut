#include "cuecut/validator/validator.hpp"

#include <gtest/gtest.h>

#include <algorithm>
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
  "production_calendar": { "day_zero_weekday": "MONDAY" },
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
  "production_calendar": { "day_zero_weekday": "MONDAY" },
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
    ASSERT_TRUE(set.add(make_spec(ConstraintType::DailyHourLimit, "HOURS", Strength::Hard,
                                  DailyHourLimitParams{600, 60}))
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
