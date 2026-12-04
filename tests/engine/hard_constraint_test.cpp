#include "cuecut/engine/hard_constraint.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/schedule.hpp"

using cuecut::engine::AvailabilityParams;
using cuecut::engine::ConstraintParams;
using cuecut::engine::ConstraintSet;
using cuecut::engine::ConstraintSpec;
using cuecut::engine::ConstraintType;
using cuecut::engine::DailyHourLimitParams;
using cuecut::engine::DayIdx;
using cuecut::engine::HardConstraint;
using cuecut::engine::HardConstraintRegistry;
using cuecut::engine::NoParams;
using cuecut::engine::Placement;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ResourceKind;
using cuecut::engine::Result;
using cuecut::engine::SceneIdx;
using cuecut::engine::Schedule;
using cuecut::engine::Slot;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;
using cuecut::engine::Strength;
using cuecut::engine::TurnaroundParams;

namespace {

// Three days (0, 1, 2); three scenes; the facts the hand-computed answers below rest on:
//   location L1: available every day.            location L2: available days 0 and 2, not 1.
//   actor A1: available days 0 and 2, not 1; no contract limit.
//   actor A2: available every day; contract stops after day 1 (inclusive), so days 0 and 1 only.
//   scene SA (index 0): at L1 with A1.
//   scene SB (index 1): at L2 with A1 and A2; shot after SA.
//   scene SC (index 2): at L1 with A2.
constexpr SceneIdx kSA{0};
constexpr SceneIdx kSB{1};
constexpr SceneIdx kSC{2};

constexpr const char* kProblemJson = R"({
  "day_count": 3,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 3 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] }
  ],
  "actors": [
    { "id": "A1", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] },
    { "id": "A2", "availability": [ { "start_day": 0, "end_day": 3 } ], "contract_stop_day": 1 }
  ],
  "scenes": [
    { "id": "SA", "location_id": "L1", "actor_ids": ["A1"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SB", "location_id": "L2", "actor_ids": ["A1", "A2"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "dependencies": ["SA"] },
    { "id": "SC", "location_id": "L1", "actor_ids": ["A2"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

ProblemInstance problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSpec spec(ConstraintType type, const std::string& tag, Strength strength = Strength::Hard,
                    std::int32_t weight = 0) {
    ConstraintSpec::Spec s;
    s.type = type;
    s.strength = strength;
    s.params = cuecut::engine::default_params(type);
    s.weight = weight;
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

ConstraintSpec location_availability(const std::string& tag) {
    ConstraintSpec::Spec s;
    s.type = ConstraintType::Availability;
    s.params = AvailabilityParams{ResourceKind::Location};
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

std::unique_ptr<HardConstraint> make(const ConstraintSpec& s) {
    Result<std::unique_ptr<HardConstraint>> made = cuecut::engine::make_hard_constraint(s);
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

// The four constraints that have an evaluator: tags AV-ACTOR, AV-LOC, CONTRACT, DEPS.
std::vector<std::unique_ptr<HardConstraint>> all_four() {
    std::vector<std::unique_ptr<HardConstraint>> out;
    out.push_back(make(spec(ConstraintType::Availability, "AV-ACTOR")));
    out.push_back(make(location_availability("AV-LOC")));
    out.push_back(make(spec(ConstraintType::ContractWindow, "CONTRACT")));
    out.push_back(make(spec(ConstraintType::Dependencies, "DEPS")));
    return out;
}

Slot slot(SceneIdx scene) { return Slot{scene, 480, 540, false}; }

Placement place(SceneIdx scene, int day, int position) {
    return Placement{DayIdx{day}, position, slot(scene)};
}

// An empty schedule for the problem, then the given placements in order. Each is (scene, day, pos).
Schedule schedule_with(const ProblemInstance& p,
                       const std::vector<std::tuple<SceneIdx, int, int>>& placed = {}) {
    Result<Schedule> created = Schedule::create(p.day_count(), p.scene_count());
    EXPECT_TRUE(created.ok());
    Schedule s = std::move(created).value();
    for (const auto& [scene, day, position] : placed) {
        const Status added = s.add_scene(DayIdx{day}, position, slot(scene));
        EXPECT_TRUE(added.ok()) << added.to_string();
    }
    return s;
}

}  // namespace

// ---- Registry ----------------------------------------------------------------------------------

TEST(HardConstraintRegistry, EveryRegisteredConstraintHasAUniqueTagAndANonEmptyExplanation) {
    const ProblemInstance p = problem();
    ConstraintSet set;
    ASSERT_TRUE(set.add(spec(ConstraintType::Availability, "AV-ACTOR")).ok());
    ASSERT_TRUE(set.add(location_availability("AV-LOC")).ok());
    ASSERT_TRUE(set.add(spec(ConstraintType::ContractWindow, "CONTRACT")).ok());
    ASSERT_TRUE(set.add(spec(ConstraintType::Dependencies, "DEPS")).ok());

    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
    const HardConstraintRegistry& registry = built.value();
    ASSERT_EQ(registry.size(), 4U);

    // Explained against a schedule that satisfies everything and one that breaks something.
    const Schedule empty = schedule_with(p);
    const Schedule broken = schedule_with(p, {{kSB, 1, 0}});  // SB on day 1: A1 and L2 are off
    std::set<std::string> tags;
    for (const auto& constraint : registry.constraints()) {
        EXPECT_FALSE(constraint->tag().empty());
        EXPECT_TRUE(tags.insert(constraint->tag()).second) << "repeated tag " << constraint->tag();
        EXPECT_FALSE(constraint->explain(p, empty).empty()) << constraint->tag();
        EXPECT_FALSE(constraint->explain(p, broken).empty()) << constraint->tag();
    }
    EXPECT_EQ(tags, (std::set<std::string>{"AV-ACTOR", "AV-LOC", "CONTRACT", "DEPS"}));
}

TEST(HardConstraintRegistry, KeepsRegistrationOrderAndFindsByTag) {
    ConstraintSet set;
    ASSERT_TRUE(set.add(spec(ConstraintType::Dependencies, "DEPS")).ok());
    ASSERT_TRUE(set.add(spec(ConstraintType::ContractWindow, "CONTRACT")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
    ASSERT_EQ(built.value().size(), 2U);
    EXPECT_EQ(built.value().constraints()[0]->tag(), "DEPS");
    EXPECT_EQ(built.value().constraints()[1]->tag(), "CONTRACT");
    ASSERT_NE(built.value().find("CONTRACT"), nullptr);
    EXPECT_EQ(built.value().find("CONTRACT")->type(), ConstraintType::ContractWindow);
    EXPECT_EQ(built.value().find("NOPE"), nullptr);
}

TEST(HardConstraintRegistry, LeavesSoftConstraintsOut) {
    ConstraintSet set;
    ASSERT_TRUE(set.add(spec(ConstraintType::Overtime, "OT", Strength::Soft, 5)).ok());
    ASSERT_TRUE(set.add(spec(ConstraintType::Dependencies, "DEPS")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
    EXPECT_EQ(built.value().size(), 1U);
    EXPECT_EQ(built.value().find("OT"), nullptr);
}

TEST(HardConstraintRegistry, RejectsAHardConstraintWithoutAnEvaluatorNamingItsTag) {
    // A hard constraint that cannot be checked must not be dropped: that would relax it silently.
    ConstraintSet set;
    ASSERT_TRUE(set.add(spec(ConstraintType::Dependencies, "DEPS")).ok());
    ConstraintSpec::Spec limit;
    limit.type = ConstraintType::FixedDateAndLocks;
    limit.params = NoParams{};
    limit.tag = "HOURS";
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(limit));
    ASSERT_TRUE(made.ok()) << made.status().to_string();
    ASSERT_TRUE(set.add(std::move(made).value()).ok());

    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_FALSE(built.ok());
    EXPECT_EQ(built.status().code(), StatusCode::InvalidArgument) << built.status().to_string();
    EXPECT_NE(built.status().context().value_or("").find("HOURS"), std::string::npos)
        << built.status().to_string();
}

TEST(HardConstraintRegistry, RejectsAvailabilityOfAKindItHasNoDataFor) {
    ConstraintSpec::Spec crew;
    crew.type = ConstraintType::Availability;
    crew.params = AvailabilityParams{ResourceKind::Crew};
    crew.tag = "AV-CREW";
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(crew));
    ASSERT_TRUE(made.ok()) << made.status().to_string();
    const Result<std::unique_ptr<HardConstraint>> built =
        cuecut::engine::make_hard_constraint(made.value());
    ASSERT_FALSE(built.ok());
    EXPECT_EQ(built.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(built.status().context().value_or("").find("AV-CREW"), std::string::npos);
}

TEST(HardConstraintRegistry, RejectsASoftSpecPassedToTheFactory) {
    const Result<std::unique_ptr<HardConstraint>> built = cuecut::engine::make_hard_constraint(
        spec(ConstraintType::Overtime, "OT", Strength::Soft, 5));
    ASSERT_FALSE(built.ok());
    EXPECT_EQ(built.status().code(), StatusCode::InvalidArgument);
    // Refused for being soft, not merely for having no evaluator.
    EXPECT_NE(built.status().message().find("soft"), std::string::npos)
        << built.status().to_string();
    EXPECT_NE(built.status().context().value_or("").find("OT"), std::string::npos);
}

TEST(HardConstraintRegistry, RejectsADuplicateTagAndStaysUnchanged) {
    HardConstraintRegistry registry;
    ASSERT_TRUE(registry.add(make(spec(ConstraintType::Dependencies, "X"))).ok());
    const Status again = registry.add(make(spec(ConstraintType::ContractWindow, "X")));
    EXPECT_EQ(again.code(), StatusCode::AlreadyExists) << again.to_string();
    EXPECT_EQ(registry.size(), 1U);
    EXPECT_EQ(registry.find("X")->type(), ConstraintType::Dependencies);
}

TEST(HardConstraintRegistry, RejectsANullConstraint) {
    HardConstraintRegistry registry;
    const Status added = registry.add(nullptr);
    EXPECT_EQ(added.code(), StatusCode::InvalidArgument) << added.to_string();
    EXPECT_EQ(registry.size(), 0U);
}

TEST(HardConstraintRegistry, RefusesWhatTheScheduleCouldNotTakeEvenWithNoConstraints) {
    // The registry makes the same checks as each constraint, so an empty one is not a loophole.
    const ProblemInstance p = problem();
    const HardConstraintRegistry registry;
    const Schedule s = schedule_with(p, {{kSA, 0, 0}});
    EXPECT_FALSE(registry.can_place(p, s, place(kSA, 2, 0)));  // already placed
    EXPECT_FALSE(registry.can_place(p, s, place(kSC, 3, 0)));  // no such day
    EXPECT_FALSE(registry.can_place(p, s, place(kSC, 0, 2)));  // position past the day's slots
    EXPECT_TRUE(registry.can_place(p, s, place(kSC, 1, 0)));

    Result<Schedule> wrong_days = Schedule::create(2, p.scene_count());
    ASSERT_TRUE(wrong_days.ok());
    EXPECT_FALSE(registry.is_satisfied(p, wrong_days.value()));
    EXPECT_FALSE(registry.can_place(p, wrong_days.value(), place(kSC, 0, 0)));
}

TEST(HardConstraintRegistry, RefusesEveryHardTypeThatHasNoEvaluatorNamingItsTag) {
    struct Case {
        ConstraintType type;
        ConstraintParams params;
    };
    const std::vector<Case> cases{
        {ConstraintType::FixedDateAndLocks, NoParams{}},
        {ConstraintType::EquipmentCapacity, NoParams{}},
    };
    for (const Case& c : cases) {
        const std::string tag = "NO-EVAL-" + std::to_string(static_cast<int>(c.type));
        SCOPED_TRACE(tag);
        ConstraintSpec::Spec s;
        s.type = c.type;
        s.params = c.params;
        s.tag = tag;
        Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
        ASSERT_TRUE(made.ok()) << made.status().to_string();

        const Result<std::unique_ptr<HardConstraint>> built =
            cuecut::engine::make_hard_constraint(made.value());
        ASSERT_FALSE(built.ok());
        EXPECT_EQ(built.status().code(), StatusCode::InvalidArgument);
        EXPECT_NE(built.status().context().value_or("").find(tag), std::string::npos)
            << built.status().to_string();

        ConstraintSet set;
        ASSERT_TRUE(set.add(std::move(made).value()).ok());
        EXPECT_FALSE(HardConstraintRegistry::from_constraints(set).ok());
    }
}

TEST(HardConstraintRegistry, AllConstraintsMustHold) {
    const ProblemInstance p = problem();
    HardConstraintRegistry registry;
    ASSERT_TRUE(registry.add(make(spec(ConstraintType::Availability, "AV-ACTOR"))).ok());
    ASSERT_TRUE(registry.add(make(spec(ConstraintType::ContractWindow, "CONTRACT"))).ok());

    // SC on day 2: A2 is available but past the contract stop. Only CONTRACT objects.
    EXPECT_TRUE(registry.find("AV-ACTOR")->can_place(p, schedule_with(p), place(kSC, 2, 0)));
    EXPECT_FALSE(registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kSC, 2, 0)));
    EXPECT_FALSE(registry.can_place(p, schedule_with(p), place(kSC, 2, 0)));
    EXPECT_TRUE(registry.can_place(p, schedule_with(p), place(kSC, 1, 0)));

    EXPECT_TRUE(registry.is_satisfied(p, schedule_with(p, {{kSC, 1, 0}})));
    EXPECT_FALSE(registry.is_satisfied(p, schedule_with(p, {{kSC, 2, 0}})));
}

TEST(HardConstraintRegistry, AnEmptyRegistryHoldsVacuously) {
    const ProblemInstance p = problem();
    const HardConstraintRegistry registry;
    EXPECT_TRUE(registry.is_satisfied(p, schedule_with(p, {{kSB, 1, 0}})));
    EXPECT_TRUE(registry.can_place(p, schedule_with(p), place(kSB, 1, 0)));
}

// ---- Each constraint, hand-computed ------------------------------------------------------------

TEST(HardConstraintAvailability, ChecksEveryActorOfTheSceneOnItsDay) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Availability, "AV-ACTOR"));
    const Schedule empty = schedule_with(p);
    // SA needs A1, who is off on day 1.
    EXPECT_TRUE(c->can_place(p, empty, place(kSA, 0, 0)));
    EXPECT_FALSE(c->can_place(p, empty, place(kSA, 1, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kSA, 2, 0)));
    // SC needs only A2, who is available all three days (the contract is a different constraint).
    EXPECT_TRUE(c->can_place(p, empty, place(kSC, 2, 0)));
    EXPECT_TRUE(c->is_satisfied(p, schedule_with(p, {{kSA, 0, 0}, {kSC, 2, 0}})));
    EXPECT_FALSE(c->is_satisfied(p, schedule_with(p, {{kSA, 1, 0}})));
}

TEST(HardConstraintAvailability, ChecksTheSceneLocationForTheLocationKind) {
    const ProblemInstance p = problem();
    const auto c = make(location_availability("AV-LOC"));
    const Schedule empty = schedule_with(p);
    // SB is at L2, which is off on day 1. SA is at L1, which is never off.
    EXPECT_TRUE(c->can_place(p, empty, place(kSB, 0, 0)));
    EXPECT_FALSE(c->can_place(p, empty, place(kSB, 1, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kSA, 1, 0)));
    EXPECT_FALSE(c->is_satisfied(p, schedule_with(p, {{kSB, 1, 0}})));
}

TEST(HardConstraintContractWindow, StopsAtTheInclusiveContractStopDay) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::ContractWindow, "CONTRACT"));
    const Schedule empty = schedule_with(p);
    // A2's contract stop is day 1, inclusive: days 0 and 1 are inside, day 2 is not.
    EXPECT_TRUE(c->can_place(p, empty, place(kSC, 1, 0)));
    EXPECT_FALSE(c->can_place(p, empty, place(kSC, 2, 0)));
    // SB has A2 too, so it also cannot go on day 2. SA has only A1, with no contract limit.
    EXPECT_FALSE(c->can_place(p, empty, place(kSB, 2, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kSA, 2, 0)));
}

TEST(HardConstraintDependencies, PutsThePredecessorOnAnEarlierDayOrSlot) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    const Schedule sa_on_day1 = schedule_with(p, {{kSA, 1, 0}});
    // SB depends on SA (day 1, slot 0).
    EXPECT_FALSE(c->can_place(p, sa_on_day1, place(kSB, 0, 0)));  // an earlier day
    EXPECT_FALSE(c->can_place(p, sa_on_day1, place(kSB, 1, 0)));  // same day, before SA
    EXPECT_TRUE(c->can_place(p, sa_on_day1, place(kSB, 1, 1)));   // same day, after SA
    EXPECT_TRUE(c->can_place(p, sa_on_day1, place(kSB, 2, 0)));   // a later day
    // The other way round: SB is placed first, then SA must go before it.
    const Schedule sb_on_day1 = schedule_with(p, {{kSB, 1, 0}});
    EXPECT_FALSE(c->can_place(p, sb_on_day1, place(kSA, 2, 0)));  // after SB
    EXPECT_FALSE(c->can_place(p, sb_on_day1, place(kSA, 1, 1)));  // same day, after SB
    EXPECT_TRUE(c->can_place(p, sb_on_day1, place(kSA, 1, 0)));   // same day, before SB: SB shifts
    EXPECT_TRUE(c->can_place(p, sb_on_day1, place(kSA, 0, 0)));   // an earlier day
}

TEST(HardConstraintDependencies, ASceneWhosePredecessorIsNotPlacedYetIsNotInViolation) {
    // Whether every scene is placed is the validator's question, not this constraint's.
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    EXPECT_TRUE(c->is_satisfied(p, schedule_with(p, {{kSB, 1, 0}})));
    EXPECT_TRUE(c->can_place(p, schedule_with(p), place(kSB, 0, 0)));
}

TEST(HardConstraintDependencies, IsSatisfiedLooksAtWholeSchedules) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    EXPECT_TRUE(c->is_satisfied(p, schedule_with(p, {{kSA, 0, 0}, {kSB, 1, 0}})));
    EXPECT_TRUE(c->is_satisfied(p, schedule_with(p, {{kSA, 0, 0}, {kSB, 0, 1}})));
    EXPECT_FALSE(c->is_satisfied(p, schedule_with(p, {{kSB, 0, 0}, {kSA, 0, 1}})));
    EXPECT_FALSE(c->is_satisfied(p, schedule_with(p, {{kSA, 2, 0}, {kSB, 1, 0}})));
}

// ---- Scenes with two actors: every actor is checked, and named when it breaks the rule ----------

namespace {

// Three days (0, 1, 2), one location open every day. Actors:
//   AO available every day, no contract.   AG, AH available days 0 and 2, off on day 1.
//   AL, AM available every day; contract starts on day 2 and has no stop (days 0 and 1 are
//   outside).
// Scenes, each with two actors so that the SECOND actor decides:
//   S1 (index 0): AO, AG.   S2 (index 1): AO, AL.   S3 (index 2): AG, AH.   S4 (index 3): AL, AM.
constexpr SceneIdx kS1{0};
constexpr SceneIdx kS2{1};
constexpr SceneIdx kS3{2};
constexpr SceneIdx kS4{3};

constexpr const char* kTwoActorsJson = R"({
  "day_count": 3,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [ { "id": "LK", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
  "actors": [
    { "id": "AO", "availability": [ { "start_day": 0, "end_day": 3 } ] },
    { "id": "AG", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] },
    { "id": "AH", "availability": [ { "start_day": 0, "end_day": 1 }, { "start_day": 2, "end_day": 3 } ] },
    { "id": "AL", "availability": [ { "start_day": 0, "end_day": 3 } ], "contract_start_day": 2 },
    { "id": "AM", "availability": [ { "start_day": 0, "end_day": 3 } ], "contract_start_day": 2 }
  ],
  "scenes": [
    { "id": "S1", "location_id": "LK", "actor_ids": ["AO", "AG"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "S2", "location_id": "LK", "actor_ids": ["AO", "AL"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "S3", "location_id": "LK", "actor_ids": ["AG", "AH"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "S4", "location_id": "LK", "actor_ids": ["AL", "AM"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

ProblemInstance two_actors_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kTwoActorsJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

}  // namespace

TEST(HardConstraintAvailability, ChecksEveryActorOfASceneAndNamesEachOneThatIsOff) {
    const ProblemInstance p = two_actors_problem();
    const auto c = make(spec(ConstraintType::Availability, "AV-ACTOR"));
    const Schedule empty = schedule_with(p);
    // S1 is AO (always there) and AG (off on day 1): the second actor alone refuses day 1.
    EXPECT_FALSE(c->can_place(p, empty, place(kS1, 1, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kS1, 0, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kS1, 2, 0)));
    EXPECT_FALSE(c->is_satisfied(p, schedule_with(p, {{kS1, 1, 0}})));

    // Only the actor who is off is named, not the one who is there.
    const std::string one = c->explain(p, schedule_with(p, {{kS1, 1, 0}}));
    EXPECT_NE(one.find("actor AG is not available"), std::string::npos) << one;
    EXPECT_EQ(one.find("actor AO"), std::string::npos) << one;

    // S3 is AG and AH, both off on day 1: both are named, one breach each, joined by "; ".
    const std::string both = c->explain(p, schedule_with(p, {{kS3, 1, 0}}));
    EXPECT_TRUE(
        both.ends_with(" Violated: scene S3 on day 1: actor AG is not available; "
                       "scene S3 on day 1: actor AH is not available."))
        << both;
}

TEST(HardConstraintContractWindow, ChecksEveryActorAndLeavesAnOpenStopOpen) {
    const ProblemInstance p = two_actors_problem();
    const auto c = make(spec(ConstraintType::ContractWindow, "CONTRACT"));
    const Schedule empty = schedule_with(p);
    // S2 is AO (no contract) and AL (starts on day 2, no stop): the second actor refuses days 0
    // and 1. Day 2, the start day and the last day of the horizon, is inside: nothing stops it.
    EXPECT_FALSE(c->can_place(p, empty, place(kS2, 0, 0)));
    EXPECT_FALSE(c->can_place(p, empty, place(kS2, 1, 0)));
    EXPECT_TRUE(c->can_place(p, empty, place(kS2, 2, 0)));

    const std::string one = c->explain(p, schedule_with(p, {{kS2, 0, 0}}));
    EXPECT_NE(one.find("actor AL is outside the contract"), std::string::npos) << one;
    EXPECT_EQ(one.find("actor AO"), std::string::npos) << one;

    // S4 is AL and AM, both outside on day 1.
    const std::string both = c->explain(p, schedule_with(p, {{kS4, 1, 0}}));
    EXPECT_TRUE(
        both.ends_with(" Violated: scene S4 on day 1: actor AL is outside the contract; "
                       "scene S4 on day 1: actor AM is outside the contract."))
        << both;
}

// ---- explain -----------------------------------------------------------------------------------

TEST(HardConstraintExplain, NamesTheTagTheSceneAndTheDayOfAViolation) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Availability, "AV-ACTOR"));
    const std::string text = c->explain(p, schedule_with(p, {{kSA, 1, 0}}));
    EXPECT_NE(text.find("AV-ACTOR"), std::string::npos) << text;
    EXPECT_NE(text.find("SA"), std::string::npos) << text;
    EXPECT_NE(text.find("A1"), std::string::npos) << text;
    EXPECT_NE(text.find("day 1"), std::string::npos) << text;
}

TEST(HardConstraintExplain, NamesBothScenesOfABrokenDependency) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    const std::string text = c->explain(p, schedule_with(p, {{kSB, 0, 0}, {kSA, 0, 1}}));
    EXPECT_NE(text.find("DEPS"), std::string::npos) << text;
    EXPECT_NE(text.find("SA"), std::string::npos) << text;
    EXPECT_NE(text.find("SB"), std::string::npos) << text;
}

TEST(HardConstraintExplain, StatesTheRuleAlsoWhenItHolds) {
    const ProblemInstance p = problem();
    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    const std::string text = c->explain(p, schedule_with(p));
    EXPECT_NE(text.find("DEPS"), std::string::npos) << text;
    EXPECT_NE(text.find("Satisfied."), std::string::npos) << text;
}

TEST(HardConstraintExplain, StartsWithTheTagAndTheTypeNameAndEndsWithTheVerdict) {
    const ProblemInstance p = problem();
    const std::vector<std::pair<std::string, ConstraintType>> expected{
        {"AV-ACTOR [AVAILABILITY]: ", ConstraintType::Availability},
        {"AV-LOC [AVAILABILITY]: ", ConstraintType::Availability},
        {"CONTRACT [CONTRACT_WINDOW]: ", ConstraintType::ContractWindow},
        {"DEPS [DEPENDENCIES]: ", ConstraintType::Dependencies},
    };
    const auto constraints = all_four();
    ASSERT_EQ(constraints.size(), expected.size());
    for (std::size_t i = 0; i < constraints.size(); ++i) {
        SCOPED_TRACE(expected[i].first);
        EXPECT_EQ(constraints[i]->type(), expected[i].second);
        const std::string text = constraints[i]->explain(p, schedule_with(p));
        EXPECT_TRUE(text.starts_with(expected[i].first)) << text;
        EXPECT_TRUE(text.ends_with(" Satisfied.")) << text;
    }
}

TEST(HardConstraintExplain, SaysNotCheckedForAScheduleThatIsNotThisProblems) {
    const ProblemInstance p = problem();
    Result<Schedule> wrong_days = Schedule::create(2, p.scene_count());
    ASSERT_TRUE(wrong_days.ok());
    for (const auto& c : all_four()) {
        SCOPED_TRACE(c->tag());
        const std::string text = c->explain(p, wrong_days.value());
        EXPECT_NE(text.find("Not checked"), std::string::npos) << text;
        EXPECT_EQ(text.find("Satisfied."), std::string::npos) << text;
        EXPECT_EQ(text.find("Violated"), std::string::npos) << text;
    }
}

// ---- Refusals ----------------------------------------------------------------------------------

TEST(HardConstraintCanPlace, RefusesAPlacementTheScheduleCouldNotTake) {
    const ProblemInstance p = problem();
    const Schedule s = schedule_with(p, {{kSA, 0, 0}});
    for (const auto& c : all_four()) {
        SCOPED_TRACE(c->tag());
        EXPECT_FALSE(c->can_place(p, s, place(kSA, 2, 0)));          // already placed
        EXPECT_FALSE(c->can_place(p, s, place(kSC, 3, 0)));          // no such day
        EXPECT_FALSE(c->can_place(p, s, place(kSC, -1, 0)));         // invalid day
        EXPECT_FALSE(c->can_place(p, s, place(kSC, 0, 2)));          // day 0 has one slot: 0..1
        EXPECT_FALSE(c->can_place(p, s, place(kSC, 0, -1)));         // negative position
        EXPECT_FALSE(c->can_place(p, s, place(SceneIdx{3}, 1, 0)));  // no such scene
        EXPECT_FALSE(c->can_place(p, s, place(SceneIdx{}, 1, 0)));   // invalid scene
        Placement bad_times = place(kSC, 1, 0);
        bad_times.slot.end_minute = bad_times.slot.start_minute;  // empty span
        EXPECT_FALSE(c->can_place(p, s, bad_times));
        Placement reversed = place(kSC, 1, 0);
        reversed.slot.start_minute = 600;
        reversed.slot.end_minute = 540;  // ends before it starts
        EXPECT_FALSE(c->can_place(p, s, reversed));
        Placement before_midnight = place(kSC, 1, 0);
        before_midnight.slot.start_minute = -1;
        EXPECT_FALSE(c->can_place(p, s, before_midnight));
        Placement past_midnight = place(kSC, 1, 0);
        past_midnight.slot.end_minute = 1441;  // a day has 1440 minutes
        EXPECT_FALSE(c->can_place(p, s, past_midnight));
        Placement last_minute = place(kSC, 1, 0);
        last_minute.slot.start_minute = 1439;
        last_minute.slot.end_minute = 1440;  // the half-open end may be 1440
        EXPECT_TRUE(c->can_place(p, s, last_minute));
        EXPECT_TRUE(c->can_place(p, s, place(kSC, 1, 0)));  // and a good one passes
    }
}

TEST(HardConstraintIsSatisfied, RefusesAScheduleThatIsNotThisProblems) {
    const ProblemInstance p = problem();
    Result<Schedule> wrong_days = Schedule::create(2, p.scene_count());
    Result<Schedule> wrong_scenes = Schedule::create(p.day_count(), 2);
    ASSERT_TRUE(wrong_days.ok());
    ASSERT_TRUE(wrong_scenes.ok());
    for (const auto& c : all_four()) {
        SCOPED_TRACE(c->tag());
        EXPECT_FALSE(c->is_satisfied(p, wrong_days.value()));
        EXPECT_FALSE(c->is_satisfied(p, wrong_scenes.value()));
        EXPECT_FALSE(c->can_place(p, wrong_days.value(), place(kSC, 0, 0)));
        EXPECT_FALSE(c->explain(p, wrong_days.value()).empty());
    }
}

// ---- canPlace agrees with isSatisfied ----------------------------------------------------------

namespace {

// Every schedule of the problem's three scenes over its three days, in every order: each scene is
// left out or put at any day and position. Deterministic (scene, then day, then position order).
void enumerate(const Schedule& from, int scene, std::vector<Schedule>& out) {
    if (scene == from.scene_count()) {
        out.push_back(from);
        return;
    }
    enumerate(from, scene + 1, out);  // the scene stays unplaced
    for (int day = 0; day < from.day_count(); ++day) {
        const int slots = static_cast<int>(from.slots_of(DayIdx{day}).size());
        for (int position = 0; position <= slots; ++position) {
            Schedule next = from;
            const Status added = next.add_scene(DayIdx{day}, position, slot(SceneIdx{scene}));
            ASSERT_TRUE(added.ok()) << added.to_string();
            enumerate(next, scene + 1, out);
        }
    }
}

}  // namespace

TEST(HardConstraintCanPlace, AgreesWithIsSatisfiedOnEverySmallCase) {
    // can_place(S, p) must equal is_satisfied(S + p) whenever is_satisfied(S) holds.
    const ProblemInstance p = problem();
    std::vector<Schedule> all;
    enumerate(schedule_with(p), 0, all);
    // Hand count. After scenes 0 and 1 there are 19 schedules: k = 0 placed: 1; k = 1: 3 + 3 = 6;
    // k = 2: 3 days for scene 0 x 4 positions for scene 1 (1 + 1 + 2 slots-plus-one on days) = 12.
    // Scene 2 is left out or goes on 3 days at (slots + 1) positions each: 1 + (3 + k) = 4 + k
    // options. Total 1*4 + 6*5 + 12*6 = 106.
    ASSERT_EQ(all.size(), 106U);

    for (const auto& c : all_four()) {
        SCOPED_TRACE(c->tag());
        int allowed = 0;
        int refused = 0;
        for (const Schedule& before : all) {
            if (!c->is_satisfied(p, before)) {
                continue;
            }
            for (int scene = 0; scene < p.scene_count(); ++scene) {
                if (before.is_scheduled(SceneIdx{scene})) {
                    continue;
                }
                for (int day = 0; day < p.day_count(); ++day) {
                    const int slots = static_cast<int>(before.slots_of(DayIdx{day}).size());
                    for (int position = 0; position <= slots; ++position) {
                        const Placement placement = place(SceneIdx{scene}, day, position);
                        Schedule after = before;
                        ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
                        const bool expected = c->is_satisfied(p, after);
                        ASSERT_EQ(c->can_place(p, before, placement), expected)
                            << "scene " << scene << " day " << day << " position " << position
                            << " into " << before.hash();
                        (expected ? allowed : refused) += 1;
                    }
                }
            }
        }
        // Not a vacuous pass: both answers occur.
        EXPECT_GT(allowed, 0);
        EXPECT_GT(refused, 0);
    }
}

// ---- M4-15: availability and contract rules, one broken schedule per rule ----------------------

namespace {

// Six days (0..5). Every fact below is chosen so that exactly one rule can break per scene:
//   locations: LK available every day.        LG available days 0, 1, 2, 4, 5 (off on day 3).
//   actors:    AK available every day.        AG available days 0, 1, 2, 4, 5 (off on day 3).
//              AC available every day; contract start 2 and stop 4, both inclusive, so the
//              days inside the contract are 2, 3, 4 and the days outside are 0, 1, 5.
//   scenes:    clean         (index 0) at LK with AK: breaks nothing on any day.
//              actor gap     (index 1) at LK with AG: only AV-ACTOR can break, on day 3.
//              location gap  (index 2) at LG with AK: only AV-LOC can break, on day 3.
//              contracted    (index 3) at LK with AC: only CONTRACT can break, on days 0, 1, 5.
// No scene has a dependency, so DEPS holds for every schedule.
constexpr SceneIdx kClean{0};
constexpr SceneIdx kActorGap{1};
constexpr SceneIdx kLocationGap{2};
constexpr SceneIdx kContracted{3};

constexpr const char* kWindowsProblemJson = R"({
  "day_count": 6,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [
    { "id": "LK", "availability": [ { "start_day": 0, "end_day": 6 } ] },
    { "id": "LG", "availability": [ { "start_day": 0, "end_day": 3 }, { "start_day": 4, "end_day": 6 } ] }
  ],
  "actors": [
    { "id": "AK", "availability": [ { "start_day": 0, "end_day": 6 } ] },
    { "id": "AG", "availability": [ { "start_day": 0, "end_day": 3 }, { "start_day": 4, "end_day": 6 } ] },
    { "id": "AC", "availability": [ { "start_day": 0, "end_day": 6 } ],
      "contract_start_day": 2, "contract_stop_day": 4 }
  ],
  "scenes": [
    { "id": "SK", "location_id": "LK", "actor_ids": ["AK"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SG", "location_id": "LK", "actor_ids": ["AG"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SL", "location_id": "LG", "actor_ids": ["AK"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "SC", "location_id": "LK", "actor_ids": ["AC"], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

ProblemInstance windows_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kWindowsProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

// The four evaluators, registered through the same path a solver uses: AV-ACTOR, AV-LOC,
// CONTRACT, DEPS, in that order.
HardConstraintRegistry windows_registry() {
    ConstraintSet set;
    EXPECT_TRUE(set.add(spec(ConstraintType::Availability, "AV-ACTOR")).ok());
    EXPECT_TRUE(set.add(location_availability("AV-LOC")).ok());
    EXPECT_TRUE(set.add(spec(ConstraintType::ContractWindow, "CONTRACT")).ok());
    EXPECT_TRUE(set.add(spec(ConstraintType::Dependencies, "DEPS")).ok());
    Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    EXPECT_TRUE(built.ok()) << built.status().to_string();
    return std::move(built).value();
}

// The tags of the registered constraints that the schedule breaks, in registration order.
std::vector<std::string> violated_tags(const HardConstraintRegistry& registry,
                                       const ProblemInstance& p, const Schedule& s) {
    std::vector<std::string> tags;
    for (const auto& constraint : registry.constraints()) {
        if (!constraint->is_satisfied(p, s)) {
            tags.push_back(constraint->tag());
        }
    }
    return tags;
}

using Tags = std::vector<std::string>;

}  // namespace

TEST(HardConstraintAvailability, ReportsOnlyTheActorTagWhenAnActorIsOffThatDay) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // The actor-gap scene needs AG, who is off on day 3. Its location LK is open and nobody has
    // a contract, so AV-LOC, CONTRACT and DEPS have nothing to object to.
    const Schedule broken = schedule_with(p, {{kActorGap, 3, 0}});
    EXPECT_EQ(violated_tags(registry, p, broken), (Tags{"AV-ACTOR"}));

    const std::string text = registry.find("AV-ACTOR")->explain(p, broken);
    EXPECT_NE(text.find("AV-ACTOR"), std::string::npos) << text;
    EXPECT_NE(text.find("Violated"), std::string::npos) << text;
    EXPECT_NE(text.find("scene SG on day 3"), std::string::npos) << text;
    EXPECT_NE(text.find("actor AG is not available"), std::string::npos) << text;
    // The other rules say they hold, rather than blaming the same breach.
    for (const char* other : {"AV-LOC", "CONTRACT", "DEPS"}) {
        EXPECT_NE(registry.find(other)->explain(p, broken).find("Satisfied."), std::string::npos)
            << other;
    }

    // Day 2 is the neighbour that is fine: AG is available.
    EXPECT_TRUE(violated_tags(registry, p, schedule_with(p, {{kActorGap, 2, 0}})).empty());
    EXPECT_FALSE(registry.find("AV-ACTOR")->can_place(p, schedule_with(p), place(kActorGap, 3, 0)));
    EXPECT_TRUE(registry.find("AV-ACTOR")->can_place(p, schedule_with(p), place(kActorGap, 2, 0)));
}

TEST(HardConstraintAvailability, ReportsOnlyTheLocationTagWhenTheLocationIsOffThatDay) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // The location-gap scene is at LG, which is off on day 3. Its actor AK is available and has
    // no contract, so only AV-LOC objects.
    const Schedule broken = schedule_with(p, {{kLocationGap, 3, 0}});
    EXPECT_EQ(violated_tags(registry, p, broken), (Tags{"AV-LOC"}));

    const std::string text = registry.find("AV-LOC")->explain(p, broken);
    EXPECT_NE(text.find("AV-LOC"), std::string::npos) << text;
    EXPECT_NE(text.find("scene SL on day 3"), std::string::npos) << text;
    EXPECT_NE(text.find("location LG is not available"), std::string::npos) << text;
    for (const char* other : {"AV-ACTOR", "CONTRACT", "DEPS"}) {
        EXPECT_NE(registry.find(other)->explain(p, broken).find("Satisfied."), std::string::npos)
            << other;
    }

    EXPECT_TRUE(violated_tags(registry, p, schedule_with(p, {{kLocationGap, 4, 0}})).empty());
    EXPECT_FALSE(
        registry.find("AV-LOC")->can_place(p, schedule_with(p), place(kLocationGap, 3, 0)));
    EXPECT_TRUE(registry.find("AV-LOC")->can_place(p, schedule_with(p), place(kLocationGap, 4, 0)));
}

TEST(HardConstraintAvailability, AnActorWithEmptyAvailabilityLeavesTheSceneNoDay) {
    // Empty availability means never available (docs/specs/domain-model.md), so every day is
    // refused for the actor. The problem therefore cannot even be built with a scene that needs
    // them (its domain is empty), which is why no schedule can be hand-broken for this case:
    // the problem refuses it, naming the scene, before any schedule exists.
    const Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(R"({
      "day_count": 3,
      "production_calendar": { "day_zero_weekday": "MONDAY" },
      "locations": [ { "id": "LK", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
      "actors": [ { "id": "AN", "availability": [] } ],
      "scenes": [
        { "id": "SN", "location_id": "LK", "actor_ids": ["AN"], "page_eighths": 8,
          "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60,
          "priority": 1 }
      ]
    })");
    ASSERT_FALSE(loaded.ok());
    EXPECT_EQ(loaded.status().code(), StatusCode::Infeasible) << loaded.status().to_string();
    EXPECT_NE(loaded.status().context().value_or("").find("SN"), std::string::npos)
        << loaded.status().to_string();
}

TEST(HardConstraintAvailability, RejectsEquipmentAvailabilityNamingItsTag) {
    // Crew and equipment are Release 2 stubs: the problem holds no data to check them against.
    // A hard constraint that cannot be checked is refused, never left out.
    ConstraintSpec::Spec equipment;
    equipment.type = ConstraintType::Availability;
    equipment.params = AvailabilityParams{ResourceKind::Equipment};
    equipment.tag = "AV-EQUIP";
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(equipment));
    ASSERT_TRUE(made.ok()) << made.status().to_string();

    const Result<std::unique_ptr<HardConstraint>> built =
        cuecut::engine::make_hard_constraint(made.value());
    ASSERT_FALSE(built.ok());
    EXPECT_EQ(built.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(built.status().context().value_or("").find("AV-EQUIP"), std::string::npos);

    ConstraintSet set;
    ASSERT_TRUE(set.add(std::move(made).value()).ok());
    EXPECT_FALSE(HardConstraintRegistry::from_constraints(set).ok());
}

TEST(HardConstraintContractWindow, AllowsTheFirstContractDay) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // AC's contract starts on day 2, inclusive: day 2 is inside.
    const Schedule s = schedule_with(p, {{kContracted, 2, 0}});
    EXPECT_TRUE(registry.find("CONTRACT")->is_satisfied(p, s));
    EXPECT_TRUE(
        registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kContracted, 2, 0)));
    EXPECT_TRUE(violated_tags(registry, p, s).empty());
}

TEST(HardConstraintContractWindow, AllowsTheLastContractDay) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // AC's contract stops on day 4, inclusive: day 4 is inside.
    const Schedule s = schedule_with(p, {{kContracted, 4, 0}});
    EXPECT_TRUE(registry.find("CONTRACT")->is_satisfied(p, s));
    EXPECT_TRUE(
        registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kContracted, 4, 0)));
    EXPECT_TRUE(violated_tags(registry, p, s).empty());
}

TEST(HardConstraintContractWindow, RejectsTheDayBeforeTheContractStart) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // Start is day 2, so day 1 is outside. AC is available on day 1, so only CONTRACT objects.
    const Schedule s = schedule_with(p, {{kContracted, 1, 0}});
    EXPECT_FALSE(registry.find("CONTRACT")->is_satisfied(p, s));
    EXPECT_FALSE(
        registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kContracted, 1, 0)));
    EXPECT_EQ(violated_tags(registry, p, s), (Tags{"CONTRACT"}));

    const std::string text = registry.find("CONTRACT")->explain(p, s);
    EXPECT_NE(text.find("CONTRACT"), std::string::npos) << text;
    EXPECT_NE(text.find("scene SC on day 1"), std::string::npos) << text;
    EXPECT_NE(text.find("actor AC is outside the contract"), std::string::npos) << text;
    for (const char* other : {"AV-ACTOR", "AV-LOC", "DEPS"}) {
        EXPECT_NE(registry.find(other)->explain(p, s).find("Satisfied."), std::string::npos)
            << other;
    }
}

TEST(HardConstraintContractWindow, RejectsTheDayAfterTheContractStop) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // Stop is day 4, so day 5 is outside; day 5 is the last day of the horizon.
    const Schedule s = schedule_with(p, {{kContracted, 5, 0}});
    EXPECT_FALSE(registry.find("CONTRACT")->is_satisfied(p, s));
    EXPECT_FALSE(
        registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kContracted, 5, 0)));
    EXPECT_EQ(violated_tags(registry, p, s), (Tags{"CONTRACT"}));
    EXPECT_NE(registry.find("CONTRACT")->explain(p, s).find("scene SC on day 5"),
              std::string::npos);
}

TEST(HardConstraintContractWindow, MatchesTheContractOnEveryDayOfTheHorizon) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // Days 0..5 against the contract 2..4 inclusive: out, out, in, in, in, out.
    const bool inside[6] = {false, false, true, true, true, false};
    for (int day = 0; day < 6; ++day) {
        SCOPED_TRACE("day " + std::to_string(day));
        const Schedule s = schedule_with(p, {{kContracted, day, 0}});
        EXPECT_EQ(registry.find("CONTRACT")->is_satisfied(p, s), inside[day]);
        EXPECT_EQ(
            registry.find("CONTRACT")->can_place(p, schedule_with(p), place(kContracted, day, 0)),
            inside[day]);
        // Never any other tag: AC is available on every day and the rest is clean.
        EXPECT_EQ(violated_tags(registry, p, s), inside[day] ? Tags{} : Tags{"CONTRACT"});
    }
}

TEST(HardConstraintRules, ReportsEachBrokenRuleByItsOwnTagInRegistrationOrder) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // Three breaches at once, on separate days: the location gap on day 3 (AV-LOC), the actor gap
    // on day 3 (AV-ACTOR), the contracted scene on day 0 (CONTRACT). Registration order is
    // AV-ACTOR, AV-LOC, CONTRACT, DEPS, and DEPS is not broken.
    const Schedule s =
        schedule_with(p, {{kContracted, 0, 0}, {kLocationGap, 3, 0}, {kActorGap, 3, 1}});
    EXPECT_EQ(violated_tags(registry, p, s), (Tags{"AV-ACTOR", "AV-LOC", "CONTRACT"}));
    EXPECT_FALSE(registry.is_satisfied(p, s));
}

TEST(HardConstraintRules, ReportsNoTagForAScheduleInsideEveryWindow) {
    const ProblemInstance p = windows_problem();
    const HardConstraintRegistry registry = windows_registry();
    // All four scenes on day 2: AG and LG are available, and AC is on the first contract day.
    const Schedule s = schedule_with(
        p, {{kClean, 2, 0}, {kActorGap, 2, 1}, {kLocationGap, 2, 2}, {kContracted, 2, 3}});
    EXPECT_TRUE(violated_tags(registry, p, s).empty());
    EXPECT_TRUE(registry.is_satisfied(p, s));
    // The clean scene is allowed on every day of the horizon.
    for (int day = 0; day < 6; ++day) {
        EXPECT_TRUE(registry.can_place(p, schedule_with(p), place(kClean, day, 0))) << day;
    }
}

// ---- M4-19: dependency rule, one broken schedule per case --------------------------------------

namespace {

// Three days (0, 1, 2), one location open every day, no actors, so only DEPS can ever object.
//   P (index 0): no dependencies.
//   Q (index 1): depends on P, so P is shot first.
//   R (index 2): depends on P and on Q.
//   X (index 3): no dependencies and nobody depends on it.
constexpr SceneIdx kP{0};
constexpr SceneIdx kQ{1};
constexpr SceneIdx kR{2};
constexpr SceneIdx kX{3};

constexpr const char* kChainProblemJson = R"({
  "day_count": 3,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [ { "id": "LK", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
  "actors": [],
  "scenes": [
    { "id": "P", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 },
    { "id": "Q", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "dependencies": ["P"] },
    { "id": "R", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1,
      "dependencies": ["P", "Q"] },
    { "id": "X", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
      "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60, "priority": 1 }
  ]
})";

ProblemInstance chain_problem() {
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(kChainProblemJson);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

}  // namespace

// The chain problem (M4-19 below) has a scene with two dependencies and a scene that two others
// wait for, which the first problem does not.
TEST(HardConstraintCanPlace, DependenciesAgreeWithIsSatisfiedOnTheChainProblemToo) {
    const ProblemInstance p = chain_problem();
    std::vector<Schedule> all;
    enumerate(schedule_with(p), 0, all);
    // Hand count, as above: each scene is left out or put at one of (3 + k) places, k scenes
    // being placed already. By the number placed: 1 + 4*3 + 6*(3*4) + 4*(3*4*5) + 1*(3*4*5*6)
    // = 1 + 12 + 72 + 240 + 360 = 685.
    ASSERT_EQ(all.size(), 685U);

    const auto c = make(spec(ConstraintType::Dependencies, "DEPS"));
    int allowed = 0;
    int refused = 0;
    for (const Schedule& before : all) {
        if (!c->is_satisfied(p, before)) {
            continue;
        }
        for (int scene = 0; scene < p.scene_count(); ++scene) {
            if (before.is_scheduled(SceneIdx{scene})) {
                continue;
            }
            for (int day = 0; day < p.day_count(); ++day) {
                const int slots = static_cast<int>(before.slots_of(DayIdx{day}).size());
                for (int position = 0; position <= slots; ++position) {
                    const Placement placement = place(SceneIdx{scene}, day, position);
                    Schedule after = before;
                    ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
                    const bool expected = c->is_satisfied(p, after);
                    ASSERT_EQ(c->can_place(p, before, placement), expected)
                        << "scene " << scene << " day " << day << " position " << position
                        << " into " << before.hash();
                    (expected ? allowed : refused) += 1;
                }
            }
        }
    }
    EXPECT_GT(allowed, 0);
    EXPECT_GT(refused, 0);
}

TEST(HardConstraintDependencies, ReportsOnlyItsTagWhenThePredecessorIsOnALaterDay) {
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    // P on day 2 and its dependent Q on day 1: Q would be shot before P.
    const Schedule broken = schedule_with(p, {{kQ, 1, 0}, {kP, 2, 0}});
    EXPECT_EQ(violated_tags(registry, p, broken), (Tags{"DEPS"}));
    EXPECT_FALSE(registry.find("DEPS")->is_satisfied(p, broken));

    const std::string text = registry.find("DEPS")->explain(p, broken);
    EXPECT_NE(text.find("DEPS"), std::string::npos) << text;
    EXPECT_NE(text.find("scene Q (day 1, slot 0) is not after its dependency P (day 2, slot 0)"),
              std::string::npos)
        << text;
    for (const char* other : {"AV-ACTOR", "AV-LOC", "CONTRACT"}) {
        EXPECT_NE(registry.find(other)->explain(p, broken).find("Satisfied."), std::string::npos)
            << other;
    }

    // Moving P to day 0 repairs it: a dependent on a later day is fine.
    EXPECT_TRUE(violated_tags(registry, p, schedule_with(p, {{kP, 0, 0}, {kQ, 1, 0}})).empty());
}

TEST(HardConstraintDependencies, ReportsOnlyItsTagWhenTheSameDayOrderIsWrong) {
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    // Day 1 holds Q at slot 0 then P at slot 1: Q is before its dependency P.
    const Schedule broken = schedule_with(p, {{kQ, 1, 0}, {kP, 1, 1}});
    EXPECT_EQ(violated_tags(registry, p, broken), (Tags{"DEPS"}));
    const std::string text = registry.find("DEPS")->explain(p, broken);
    EXPECT_NE(text.find("scene Q (day 1, slot 0) is not after its dependency P (day 1, slot 1)"),
              std::string::npos)
        << text;
}

TEST(HardConstraintDependencies, AllowsTheSameDayWhenThePredecessorComesFirst) {
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    // P at slot 0 and Q at slot 1 of day 1: P first, so fine.
    EXPECT_TRUE(violated_tags(registry, p, schedule_with(p, {{kP, 1, 0}, {kQ, 1, 1}})).empty());
    // Other scenes in between make no difference: P slot 0, X slot 1, Q slot 2.
    EXPECT_TRUE(
        violated_tags(registry, p, schedule_with(p, {{kP, 1, 0}, {kX, 1, 1}, {kQ, 1, 2}})).empty());
}

TEST(HardConstraintDependencies, ASceneWithAnUnplacedPredecessorIsNotInViolation) {
    // The rule judges the schedule by what it holds; that P is placed at all is the validator's
    // question (docs/specs/constraints.md, rule 2).
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    const Schedule q_alone = schedule_with(p, {{kQ, 1, 0}});
    EXPECT_TRUE(violated_tags(registry, p, q_alone).empty());
    EXPECT_NE(registry.find("DEPS")->explain(p, q_alone).find("Satisfied."), std::string::npos);

    // It does not free P to go anywhere: P is still refused after Q (day 2) and on Q's own day
    // after Q's slot, and allowed before Q (day 0, or day 1 at slot 0, where Q moves down).
    const auto* deps = registry.find("DEPS");
    EXPECT_FALSE(deps->can_place(p, q_alone, place(kP, 2, 0)));
    EXPECT_FALSE(deps->can_place(p, q_alone, place(kP, 1, 1)));
    EXPECT_TRUE(deps->can_place(p, q_alone, place(kP, 1, 0)));
    EXPECT_TRUE(deps->can_place(p, q_alone, place(kP, 0, 0)));
}

TEST(HardConstraintDependencies, ChecksEveryDependencyOfASceneAndNamesOnlyTheBrokenOne) {
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    // R needs P and Q. P is on day 0 (before R, fine). Q is on day 1 at slot 1 and R on day 1 at
    // slot 0, so R is before Q: one breach, of Q only.
    const Schedule broken = schedule_with(p, {{kP, 0, 0}, {kR, 1, 0}, {kQ, 1, 1}});
    EXPECT_EQ(violated_tags(registry, p, broken), (Tags{"DEPS"}));
    const std::string text = registry.find("DEPS")->explain(p, broken);
    EXPECT_NE(text.find("scene R (day 1, slot 0) is not after its dependency Q (day 1, slot 1)"),
              std::string::npos)
        << text;
    EXPECT_EQ(text.find("dependency P"), std::string::npos) << text;

    // Q after R's slot is also wrong for a placement: with P and R placed, Q may not go after R.
    const Schedule p_and_r = schedule_with(p, {{kP, 0, 0}, {kR, 1, 0}});
    EXPECT_FALSE(registry.find("DEPS")->can_place(p, p_and_r, place(kQ, 1, 1)));
    EXPECT_FALSE(registry.find("DEPS")->can_place(p, p_and_r, place(kQ, 2, 0)));
    EXPECT_TRUE(registry.find("DEPS")->can_place(p, p_and_r, place(kQ, 1, 0)));
    EXPECT_TRUE(registry.find("DEPS")->can_place(p, p_and_r, place(kQ, 0, 1)));
}

TEST(HardConstraintDependencies, DoesNotConstrainScenesWithoutADependencyRelation) {
    const ProblemInstance p = chain_problem();
    const HardConstraintRegistry registry = windows_registry();
    // X is unrelated to every scene, so any day and position is allowed, before or after them.
    const Schedule s = schedule_with(p, {{kP, 1, 0}, {kQ, 1, 1}});
    for (int day = 0; day < 3; ++day) {
        const int slots = static_cast<int>(s.slots_of(DayIdx{day}).size());
        for (int position = 0; position <= slots; ++position) {
            EXPECT_TRUE(registry.find("DEPS")->can_place(p, s, place(kX, day, position)))
                << "day " << day << " position " << position;
        }
    }
}

TEST(ProblemInstance, RejectsATwoSceneDependencyCycleFromJsonNamingBothScenes) {
    // S-A needs S-B and S-B needs S-A: neither can be shot first.
    const Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(R"({
      "day_count": 3,
      "production_calendar": { "day_zero_weekday": "MONDAY" },
      "locations": [ { "id": "LK", "availability": [ { "start_day": 0, "end_day": 3 } ] } ],
      "actors": [],
      "scenes": [
        { "id": "S-A", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
          "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60,
          "priority": 1, "dependencies": ["S-B"] },
        { "id": "S-B", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
          "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60,
          "priority": 1, "dependencies": ["S-A"] },
        { "id": "S-C", "location_id": "LK", "actor_ids": [], "page_eighths": 8,
          "interior_exterior": "INTERIOR", "day_night": "DAY", "duration_minutes": 60,
          "priority": 1, "dependencies": ["S-A"] }
      ]
    })");
    ASSERT_FALSE(loaded.ok());
    EXPECT_EQ(loaded.status().code(), StatusCode::Infeasible) << loaded.status().to_string();
    EXPECT_EQ(loaded.status().message(), "scene dependencies form a cycle");
    const std::string context = loaded.status().context().value_or("");
    EXPECT_NE(context.find("S-A"), std::string::npos) << context;
    EXPECT_NE(context.find("S-B"), std::string::npos) << context;
    // S-C only follows the cycle; it is not part of it.
    EXPECT_EQ(context.find("S-C"), std::string::npos) << context;
}

// ---- DailyHourLimit: scene time, setup, transitions and meals against the calendar's day -------
//
// One problem of five days and ten scenes; every expected value below is worked out from these
// facts.
//   calendar: day 0 is a Monday. Mon, Tue, Wed work 09:00-17:00 (540..1020, 480 minutes). One meal,
//   starting 720..780, 60 minutes. Overtime limit 60. Buffers: setup 10 (the default for a location
//   that states none), transition 5. Day 3 (Thursday) is an exceptional day 540..720 (180 minutes).
//   Day 4 (Friday) is not worked.
//   locations: L1 states setup 20; L2 states setup 0 (stated, so NOT the calendar's 10); L3 states
//   none, so it takes the calendar's 10.
//   scenes (duration in minutes):  E1 L1 200   E2 L1 100   E3 L3 140   O3 L3 141   H2 L2 480
//                                  H3 L3 480   K1 L2 240   K2 L2 241   J1 L2 460   J2 L2 461
//
// Days 0..2: the lunch fits (720 + 60 = 780 <= 1020), so capacity is 480 - 60 = 420 and the meals
//   are 60. Regular day = capacity + meals = 480, allowed = 480 + 60 overtime = 540.
// Day 3: the lunch cannot start before 720 and would end at 780 > 720, so it is not taken. Capacity
//   180, meals 0, regular 180, allowed 180 + 60 = 240.
// Load of a day = sum of durations + one setup per location visit + 5 per gap between consecutive
//   scenes + meals taken that day. The meals are on both sides, so they cancel; they are listed so
//   the sum is the one written in docs/specs/constraints.md.
namespace {

constexpr SceneIdx kE1{0};
constexpr SceneIdx kE2{1};
constexpr SceneIdx kE3{2};
constexpr SceneIdx kO3{3};
constexpr SceneIdx kH2{4};
constexpr SceneIdx kH3{5};
constexpr SceneIdx kK1{6};
constexpr SceneIdx kK2{7};
constexpr SceneIdx kJ1{8};
constexpr SceneIdx kJ2{9};

std::string limit_scene(const std::string& id, const std::string& location, int minutes) {
    return R"({ "id": ")" + id + R"(", "location_id": ")" + location +
           R"(", "actor_ids": ["A1"], "page_eighths": 8, "interior_exterior": "INTERIOR",)"
           R"( "day_night": "DAY", "duration_minutes": )" +
           std::to_string(minutes) + R"(, "priority": 1 })";
}

// `cap` is an extra calendar member such as `, "max_daily_working_minutes": 400`, or empty.
ProblemInstance limit_problem(const std::string& cap = "") {
    const std::string json =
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
  "scenes": [ )" +
        limit_scene("E1", "L1", 200) + ", " + limit_scene("E2", "L1", 100) + ", " +
        limit_scene("E3", "L3", 140) + ", " + limit_scene("O3", "L3", 141) + ", " +
        limit_scene("H2", "L2", 480) + ", " + limit_scene("H3", "L3", 480) + ", " +
        limit_scene("K1", "L2", 240) + ", " + limit_scene("K2", "L2", 241) + ", " +
        limit_scene("J1", "L2", 460) + ", " + limit_scene("J2", "L2", 461) + R"( ]
})";
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

// The parameters are validated and carried; the calendar defines the limit (constraints.md).
ConstraintSpec hours_spec(const std::string& tag, DailyHourLimitParams params = {1440, 0}) {
    ConstraintSpec::Spec s;
    s.type = ConstraintType::DailyHourLimit;
    s.params = params;
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

std::unique_ptr<HardConstraint> hours() { return make(hours_spec("HOURS")); }

// The scenes in order on one day, each at the end of the day.
Schedule day_of_scenes(const ProblemInstance& p, int day, const std::vector<SceneIdx>& scenes) {
    std::vector<std::tuple<SceneIdx, int, int>> placed;
    for (std::size_t i = 0; i < scenes.size(); ++i) {
        placed.emplace_back(scenes[i], day, static_cast<int>(i));
    }
    return schedule_with(p, placed);
}

}  // namespace

TEST(HardConstraintDailyHourLimit, ExactlyAtTheLimitIsLegal) {
    const ProblemInstance p = limit_problem();
    // E1, E2, E3 on day 0: durations 200 + 100 + 140 = 440. Setup: E1 opens a visit at L1 (20); E2
    // is at L1 again, no new visit; E3 opens L3, which states none, so the calendar's 10: 30.
    // Transitions: two gaps x 5 = 10. Meals 60. Load 440 + 30 + 10 + 60 = 540 = allowed 540.
    const Schedule s = day_of_scenes(p, 0, {kE1, kE2, kE3});
    EXPECT_TRUE(hours()->is_satisfied(p, s));
    // The same answer one scene at a time: E3 goes on the end of a day holding E1, E2.
    EXPECT_TRUE(hours()->can_place(p, day_of_scenes(p, 0, {kE1, kE2}), place(kE3, 0, 2)));
}

TEST(HardConstraintDailyHourLimit, OneMinuteOverTheLimitIsAViolation) {
    const ProblemInstance p = limit_problem();
    // O3 lasts 141: durations 441, setup 30, transitions 10, meals 60 = 541 > 540.
    const Schedule s = day_of_scenes(p, 0, {kE1, kE2, kO3});
    EXPECT_FALSE(hours()->is_satisfied(p, s));
    EXPECT_FALSE(hours()->can_place(p, day_of_scenes(p, 0, {kE1, kE2}), place(kO3, 0, 2)));
}

TEST(HardConstraintDailyHourLimit, SetupIsPaidOncePerLocationVisitNotOncePerScene) {
    const ProblemInstance p = limit_problem();
    // E1, E3, E2: the unit returns to L1, so L1's setup is paid twice: 20 + 10 + 20 = 50.
    // Durations 440, transitions 10, meals 60: 560 > 540. The same three scenes in the order
    // E1, E2, E3 are legal (540 above), so the running order matters.
    EXPECT_FALSE(hours()->is_satisfied(p, day_of_scenes(p, 0, {kE1, kE3, kE2})));
    EXPECT_TRUE(hours()->is_satisfied(p, day_of_scenes(p, 0, {kE1, kE2, kE3})));
}

TEST(HardConstraintDailyHourLimit, AStatedZeroSetupIsNotTheCalendarDefault) {
    const ProblemInstance p = limit_problem();
    // H2 is at L2, which states setup 0: 480 + 0 + no transition + meals 60 = 540 = allowed: legal.
    EXPECT_TRUE(hours()->is_satisfied(p, day_of_scenes(p, 0, {kH2})));
    // H3 is at L3, which states none, so the calendar's 10 applies: 480 + 10 + 60 = 550 > 540.
    EXPECT_FALSE(hours()->is_satisfied(p, day_of_scenes(p, 0, {kH3})));
}

TEST(HardConstraintDailyHourLimit, AShortDayWithoutLunchCountsNoMealOnEitherSide) {
    const ProblemInstance p = limit_problem();
    // Day 3 is 540..720: the lunch is not taken, so meals are 0 and the allowed time is
    // 180 + 0 + 60 = 240. K1 at L2 (setup 0): 240 + 0 + 0 + 0 = 240 = allowed: legal.
    EXPECT_TRUE(hours()->is_satisfied(p, day_of_scenes(p, 3, {kK1})));
    // K2 lasts 241: 241 > 240.
    EXPECT_FALSE(hours()->is_satisfied(p, day_of_scenes(p, 3, {kK2})));
}

TEST(HardConstraintDailyHourLimit, TheCalendarsDailyCapShortensTheRegularDay) {
    // Cap 400 net minutes: capacity min(420, 400) = 400, regular 400 + 60 = 460, allowed 520.
    const ProblemInstance capped = limit_problem(R"(, "max_daily_working_minutes": 400)");
    // J1 at L2: 460 + 0 + 0 + 60 = 520 = allowed: legal. J2 lasts 461: 521 > 520.
    EXPECT_TRUE(hours()->is_satisfied(capped, day_of_scenes(capped, 0, {kJ1})));
    EXPECT_FALSE(hours()->is_satisfied(capped, day_of_scenes(capped, 0, {kJ2})));
    // Without the cap the allowed time is 540, and J2 (521) is legal.
    const ProblemInstance open = limit_problem();
    EXPECT_TRUE(hours()->is_satisfied(open, day_of_scenes(open, 0, {kJ2})));
}

TEST(HardConstraintDailyHourLimit, ASchedulingDayTheCalendarDoesNotWorkIsABreach) {
    const ProblemInstance p = limit_problem();
    // Day 4 is a Friday with no hours: the calendar does not work it, and compute_day_overtime
    // refuses a shooting day there. K1 (240 minutes) would fit a worked day of 240, but not this.
    EXPECT_FALSE(hours()->is_satisfied(p, day_of_scenes(p, 4, {kK1})));
    EXPECT_FALSE(hours()->can_place(p, schedule_with(p), place(kK1, 4, 0)));
}

TEST(HardConstraintDailyHourLimit, DaysWithoutScenesAskNothing) {
    const ProblemInstance p = limit_problem();
    EXPECT_TRUE(hours()->is_satisfied(p, schedule_with(p)));  // no slot anywhere, Friday included
}

TEST(HardConstraintDailyHourLimit, EachDayIsJudgedOnItsOwn) {
    const ProblemInstance p = limit_problem();
    // Day 0 holds E1, E2, E3 (540, legal); day 1 holds H3 (550, over). Only day 1 breaks.
    const Schedule s = schedule_with(p, {{kE1, 0, 0}, {kE2, 0, 1}, {kE3, 0, 2}, {kH3, 1, 0}});
    EXPECT_FALSE(hours()->is_satisfied(p, s));
    const std::string text = hours()->explain(p, s);
    EXPECT_NE(text.find("day 1 (scenes H3)"), std::string::npos) << text;
    EXPECT_EQ(text.find("day 0"), std::string::npos) << text;
}

TEST(HardConstraintDailyHourLimit, TheCalendarNotTheParametersDefinesTheLimit) {
    const ProblemInstance p = limit_problem();
    // The spec's own numbers (here 1 + 0 minutes) are validated but not read: E1, E2, E3 stays
    // legal because the calendar allows 540. Recorded in docs/specs/constraints.md.
    const auto c = make(hours_spec("TINY", DailyHourLimitParams{1, 0}));
    EXPECT_TRUE(c->is_satisfied(p, day_of_scenes(p, 0, {kE1, kE2, kE3})));
}

TEST(HardConstraintDailyHourLimit, ExplainNamesTheDayTheScenesAndEveryPartOfTheSum) {
    const ProblemInstance p = limit_problem();
    const std::string text = hours()->explain(p, day_of_scenes(p, 0, {kE1, kE2, kO3}));
    EXPECT_EQ(text.rfind("HOURS [DAILY_HOUR_LIMIT]: ", 0), 0U) << text;
    EXPECT_NE(text.find("Violated: day 0 (scenes E1, E2, O3): needs 541 minutes (scenes 441, "
                        "setup 30, transitions 10, meals 60) but at most 540 are allowed "
                        "(regular day 480 plus 60 overtime)."),
              std::string::npos)
        << text;
    EXPECT_NE(hours()->explain(p, day_of_scenes(p, 0, {kE1, kE2, kE3})).find("Satisfied."),
              std::string::npos);
    EXPECT_NE(hours()
                  ->explain(p, day_of_scenes(p, 4, {kK1}))
                  .find("day 4 (scenes K1): the calendar does not work this day"),
              std::string::npos);
}

TEST(HardConstraintDailyHourLimit, IsInTheRegistryAndCarriesItsTagAndType) {
    const auto c = hours();
    EXPECT_EQ(c->tag(), "HOURS");
    EXPECT_EQ(c->type(), ConstraintType::DailyHourLimit);
    ConstraintSet set;
    ASSERT_TRUE(set.add(hours_spec("HOURS")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
    EXPECT_NE(built.value().find("HOURS"), nullptr);
}

TEST(HardConstraintDailyHourLimit, RefusesAScheduleThatIsNotThisProblemsAndAPlacementItCannotTake) {
    const ProblemInstance p = limit_problem();
    Result<Schedule> wrong = Schedule::create(2, p.scene_count());
    ASSERT_TRUE(wrong.ok());
    EXPECT_FALSE(hours()->is_satisfied(p, wrong.value()));
    EXPECT_FALSE(hours()->can_place(p, wrong.value(), place(kE1, 0, 0)));
    // Position 3 on an empty day is outside 0..0.
    EXPECT_FALSE(hours()->can_place(p, schedule_with(p), place(kE1, 0, 3)));
}

// can_place(S, p) must equal is_satisfied(S + p) whenever S is satisfied. A seeded walk over both
// calendars: scenes are put on random days at random positions, and the answer is compared with
// the schedule rebuilt with the scene in. Plain modulo on mt19937_64 so the walk is the same on
// every platform.
TEST(HardConstraintDailyHourLimit, CanPlaceAgreesWithIsSatisfiedOnRandomPlacements) {
    const std::vector<ProblemInstance> problems{
        limit_problem(), limit_problem(R"(, "max_daily_working_minutes": 400)")};
    std::mt19937_64 rng{20261204};
    int allowed = 0;
    int refused = 0;
    for (const ProblemInstance& p : problems) {
        const auto c = hours();
        for (int round = 0; round < 400; ++round) {
            Schedule s = schedule_with(p);
            for (int step = 0; step < 14; ++step) {
                const int scene =
                    static_cast<int>(rng() % static_cast<std::uint64_t>(p.scene_count()));
                if (s.is_scheduled(SceneIdx{scene})) {
                    continue;
                }
                const int day = static_cast<int>(rng() % static_cast<std::uint64_t>(p.day_count()));
                const int slots = static_cast<int>(s.slots_of(DayIdx{day}).size());
                const int position =
                    static_cast<int>(rng() % static_cast<std::uint64_t>(slots + 1));
                const Placement placement = place(SceneIdx{scene}, day, position);

                ASSERT_TRUE(c->is_satisfied(p, s));  // the walk only keeps satisfied schedules
                Schedule after = s;
                ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
                const bool expected = c->is_satisfied(p, after);
                ASSERT_EQ(c->can_place(p, s, placement), expected)
                    << "scene " << scene << " day " << day << " position " << position;
                if (expected) {
                    ++allowed;
                    s = std::move(after);
                } else {
                    ++refused;
                }
            }
        }
    }
    // Not a vacuous pass: both answers occur many times.
    EXPECT_GT(allowed, 100);
    EXPECT_GT(refused, 100);
}

// ---- Turnaround: the gap between an actor's wrap and their next call
// --------------------------------
//
// Four days (0..3) and eight scenes; the calendar's minimum turnaround is a parameter of the
// problem (660 minutes unless a test says otherwise). Times are minutes since midnight; a day is
// 1440.
//   actor A1: X, Y, Z, W, R.       actor A2: W, V, T.       actor A3: U, T, R.
//   X A1   Y A1   Z A1   W A1+A2   V A2   U A3   T A2+A3   R A1+A3
// Gap = (later day - earlier day) x 1440 + call - wrap, where wrap is the latest end and call the
// earliest start among the actor's slots of a day, and only an actor's consecutive working days are
// compared.
namespace {

constexpr SceneIdx kScX{0};
constexpr SceneIdx kScY{1};
constexpr SceneIdx kScZ{2};
constexpr SceneIdx kScW{3};
constexpr SceneIdx kScV{4};

std::string turn_scene(const std::string& id, const std::string& actors) {
    return R"({ "id": ")" + id + R"(", "location_id": "L1", "actor_ids": [)" + actors +
           R"(], "page_eighths": 8, "interior_exterior": "INTERIOR", "day_night": "DAY",)"
           R"( "duration_minutes": 60, "priority": 1 })";
}

ProblemInstance turn_problem(int minimum = 660, int days = 4) {
    const std::string json =
        R"({ "day_count": )" + std::to_string(days) +
        R"(, "production_calendar": { "day_zero_weekday": "MONDAY", "min_turnaround_minutes": )" +
        std::to_string(minimum) + R"( },
  "locations": [ { "id": "L1", "availability": [ { "start_day": 0, "end_day": )" +
        std::to_string(days) + R"( } ] } ],
  "actors": [
    { "id": "A1", "availability": [ { "start_day": 0, "end_day": )" +
        std::to_string(days) + R"( } ] },
    { "id": "A2", "availability": [ { "start_day": 0, "end_day": )" +
        std::to_string(days) + R"( } ] },
    { "id": "A3", "availability": [ { "start_day": 0, "end_day": )" +
        std::to_string(days) + R"( } ] }
  ],
  "scenes": [ )" +
        turn_scene("X", R"("A1")") + ", " + turn_scene("Y", R"("A1")") + ", " +
        turn_scene("Z", R"("A1")") + ", " + turn_scene("W", R"("A1", "A2")") + ", " +
        turn_scene("V", R"("A2")") + ", " + turn_scene("U", R"("A3")") + ", " +
        turn_scene("T", R"("A2", "A3")") + ", " + turn_scene("R", R"("A1", "A3")") + R"( ]
})";
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

struct Timed {
    SceneIdx scene;
    int day;
    int start;
    int end;
};

// The slots added to the end of their day, in the order given.
Schedule turn_schedule(const ProblemInstance& p, const std::vector<Timed>& placed) {
    Result<Schedule> created = Schedule::create(p.day_count(), p.scene_count());
    EXPECT_TRUE(created.ok());
    Schedule s = std::move(created).value();
    for (const Timed& t : placed) {
        const int position = static_cast<int>(s.slots_of(DayIdx{t.day}).size());
        const Status added =
            s.add_scene(DayIdx{t.day}, position, Slot{t.scene, t.start, t.end, false});
        EXPECT_TRUE(added.ok()) << added.to_string();
    }
    return s;
}

Placement turn_place(SceneIdx scene, int day, int position, int start, int end) {
    return Placement{DayIdx{day}, position, Slot{scene, start, end, false}};
}

ConstraintSpec turnaround_spec(const std::string& tag,
                               TurnaroundParams params = TurnaroundParams{1}) {
    ConstraintSpec::Spec s;
    s.type = ConstraintType::Turnaround;
    s.params = params;
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

std::unique_ptr<HardConstraint> turnaround() { return make(turnaround_spec("REST")); }

}  // namespace

TEST(HardConstraintTurnaround, AGapExactlyEqualToTheMinimumIsLegal) {
    const ProblemInstance p = turn_problem();
    // X wraps day 0 at 1320; Y calls day 1 at 540: 1 x 1440 + 540 - 1320 = 660 = the minimum.
    const Schedule s = turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 540, 600}});
    EXPECT_TRUE(turnaround()->is_satisfied(p, s));
}

TEST(HardConstraintTurnaround, AGapOneMinuteUnderTheMinimumIsAViolation) {
    const ProblemInstance p = turn_problem();
    // Y calls at 539 instead: 1440 + 539 - 1320 = 659 < 660.
    const Schedule s = turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 539, 599}});
    EXPECT_FALSE(turnaround()->is_satisfied(p, s));
}

TEST(HardConstraintTurnaround, AMinimumOfZeroMeansNoRule) {
    const ProblemInstance p = turn_problem(0);
    // The same schedule: the gap is 659, and with no minimum nothing is wrong. A gap of 1 minute
    // (wrap 1439 on day 0, call 0 on day 1: 1440 + 0 - 1439 = 1) is fine too.
    EXPECT_TRUE(turnaround()->is_satisfied(
        p, turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 539, 599}})));
    EXPECT_TRUE(
        turnaround()->is_satisfied(p, turn_schedule(p, {{kScX, 0, 1380, 1439}, {kScY, 1, 0, 60}})));
    EXPECT_TRUE(turnaround()->can_place(p, turn_schedule(p, {{kScX, 0, 1380, 1439}}),
                                        turn_place(kScY, 1, 0, 0, 60)));
}

TEST(HardConstraintTurnaround, DaysWithoutWorkBetweenTwoCallsAreSimplyMoreRest) {
    const ProblemInstance p = turn_problem();
    // X wraps day 0 at 1380; the next call is Y on day 2 at 0: 2 x 1440 + 0 - 1380 = 1500 >= 660.
    EXPECT_TRUE(
        turnaround()->is_satisfied(p, turn_schedule(p, {{kScX, 0, 1320, 1380}, {kScY, 2, 0, 60}})));
}

TEST(HardConstraintTurnaround, TheWrapIsTheLatestEndAndTheCallTheEarliestStartOfTheDay) {
    const ProblemInstance p = turn_problem();
    // Day 0 holds A1's X (540-600) then Z (1260-1320): wrap 1320, not 600. Day 1 holds A1's Y
    // (600-660) then W (539-599): call 539, not 600. Gap 1440 + 539 - 1320 = 659 < 660.
    const Schedule s = turn_schedule(
        p, {{kScX, 0, 540, 600}, {kScZ, 0, 1260, 1320}, {kScY, 1, 600, 660}, {kScW, 1, 539, 599}});
    EXPECT_FALSE(turnaround()->is_satisfied(p, s));
    // With W at 540 the call is 540 and the gap is 660: legal.
    const Schedule ok = turn_schedule(
        p, {{kScX, 0, 540, 600}, {kScZ, 0, 1260, 1320}, {kScY, 1, 600, 660}, {kScW, 1, 540, 600}});
    EXPECT_TRUE(turnaround()->is_satisfied(p, ok));
}

TEST(HardConstraintTurnaround, DifferentActorsAreNotComparedWithEachOther) {
    const ProblemInstance p = turn_problem();
    // X is A1's, V is A2's: A1 wraps day 0 at 1380 and A2 calls day 1 at 0, a 60 minute gap between
    // two different people. Each actor works one day only, so nothing is compared.
    EXPECT_TRUE(
        turnaround()->is_satisfied(p, turn_schedule(p, {{kScX, 0, 1320, 1380}, {kScV, 1, 0, 60}})));
}

TEST(HardConstraintTurnaround, EveryActorOfASceneIsChecked) {
    const ProblemInstance p = turn_problem();
    // W has A1 and A2. A2 wraps V on day 0 at 1320 and is called for W on day 1 at 539: 659 < 660.
    // A1 does not work day 0, so only A2 is short.
    const Schedule s = turn_schedule(p, {{kScV, 0, 1260, 1320}, {kScW, 1, 539, 599}});
    EXPECT_FALSE(turnaround()->is_satisfied(p, s));
    const std::string text = turnaround()->explain(p, s);
    EXPECT_NE(text.find("actor A2"), std::string::npos) << text;
    EXPECT_EQ(text.find("actor A1"), std::string::npos) << text;
}

TEST(HardConstraintTurnaround, CanPlaceLooksAtThePreviousNeighbour) {
    const ProblemInstance p = turn_problem();
    // A1: X wraps day 0 at 1320 and Z calls day 2 at 540. Y goes on day 1.
    const Schedule before = turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScZ, 2, 540, 600}});
    ASSERT_TRUE(turnaround()->is_satisfied(p, before));
    // Y 540-600: previous gap 1440 + 540 - 1320 = 660 ok; next gap 1440 + 540 - 600 = 1380 ok.
    EXPECT_TRUE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 540, 600)));
    // Y 539-599: previous gap 659 < 660. The next gap, 1440 + 540 - 599 = 1381, is fine.
    EXPECT_FALSE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 539, 599)));
}

TEST(HardConstraintTurnaround, CanPlaceLooksAtTheNextNeighbour) {
    const ProblemInstance p = turn_problem();
    const Schedule before = turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScZ, 2, 540, 600}});
    ASSERT_TRUE(turnaround()->is_satisfied(p, before));
    // Y 1380-1439: previous gap 1440 + 1380 - 1320 = 1500 ok; next gap 1440 + 540 - 1439 = 541 <
    // 660.
    EXPECT_FALSE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 1380, 1439)));
    // Y 1320-1380: next gap 1440 + 540 - 1380 = 600 < 660 too; Y 1260-1320: 660 = ok, and previous
    // gap 1440 + 1260 - 1320 = 1380 ok.
    EXPECT_FALSE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 1320, 1380)));
    EXPECT_TRUE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 1260, 1320)));
}

TEST(HardConstraintTurnaround, CanPlaceOnADayTheActorAlreadyWorksChangesTheWrapAndTheCall) {
    const ProblemInstance p = turn_problem();
    // A1: X on day 0 (1260-1320), Z on day 1 (540-600): gap 1440 + 540 - 1320 = 660, legal.
    const Schedule before = turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScZ, 1, 540, 600}});
    ASSERT_TRUE(turnaround()->is_satisfied(p, before));
    // Y on day 0 ending at 1380 moves A1's wrap to 1380: 1440 + 540 - 1380 = 600 < 660.
    EXPECT_FALSE(turnaround()->can_place(p, before, turn_place(kScY, 0, 1, 1320, 1380)));
    // Y on day 0 inside the day (1200-1260) leaves wrap 1320 and call/wrap unchanged: legal.
    EXPECT_TRUE(turnaround()->can_place(p, before, turn_place(kScY, 0, 0, 1200, 1260)));
    // Y on day 1 at 480-540 moves A1's call to 480: 1440 + 480 - 1320 = 600 < 660.
    EXPECT_FALSE(turnaround()->can_place(p, before, turn_place(kScY, 1, 0, 480, 540)));
}

TEST(HardConstraintTurnaround, TheCalendarNotTheParametersDefinesTheMinimum) {
    const ProblemInstance p = turn_problem();
    // The spec says 1 minute; the calendar says 660, and 659 still breaks the rule.
    const auto c = make(turnaround_spec("TINY", TurnaroundParams{1}));
    EXPECT_FALSE(
        c->is_satisfied(p, turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 539, 599}})));
}

TEST(HardConstraintTurnaround, ExplainNamesTheActorTheDaysTheScenesAndTheMinutes) {
    const ProblemInstance p = turn_problem();
    const std::string text =
        turnaround()->explain(p, turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 539, 599}}));
    EXPECT_EQ(text.rfind("REST [TURNAROUND]: ", 0), 0U) << text;
    EXPECT_NE(text.find("Violated: actor A1: wraps on day 0 at minute 1320 (scene X) and is next "
                        "called on day 1 at minute 539 (scene Y): 659 minutes of rest, at least "
                        "660 are required."),
              std::string::npos)
        << text;
    EXPECT_NE(turnaround()
                  ->explain(p, turn_schedule(p, {{kScX, 0, 1260, 1320}, {kScY, 1, 540, 600}}))
                  .find("Satisfied."),
              std::string::npos);
}

TEST(HardConstraintTurnaround, IsInTheRegistryAndCarriesItsTagAndType) {
    const auto c = turnaround();
    EXPECT_EQ(c->tag(), "REST");
    EXPECT_EQ(c->type(), ConstraintType::Turnaround);
    ConstraintSet set;
    ASSERT_TRUE(set.add(turnaround_spec("REST")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
}

// can_place(S, p) must equal is_satisfied(S + p) whenever S is satisfied. A seeded walk: scenes go
// on random days at random positions with random times, and the answer is compared with the
// schedule rebuilt with the slot in. Plain modulo on mt19937_64, so the walk is the same
// everywhere.
TEST(HardConstraintTurnaround, CanPlaceAgreesWithIsSatisfiedOnRandomPlacements) {
    const ProblemInstance p = turn_problem(660, 5);
    const auto c = turnaround();
    std::mt19937_64 rng{20261204};
    int allowed = 0;
    int refused = 0;
    for (int round = 0; round < 600; ++round) {
        Schedule s = turn_schedule(p, {});
        for (int step = 0; step < 12; ++step) {
            const int scene = static_cast<int>(rng() % static_cast<std::uint64_t>(p.scene_count()));
            if (s.is_scheduled(SceneIdx{scene})) {
                continue;
            }
            const int day = static_cast<int>(rng() % static_cast<std::uint64_t>(p.day_count()));
            const int slots = static_cast<int>(s.slots_of(DayIdx{day}).size());
            const int position = static_cast<int>(rng() % static_cast<std::uint64_t>(slots + 1));
            const int start = static_cast<int>(rng() % 1371U);           // 0..1370
            const int end = start + 30 + static_cast<int>(rng() % 31U);  // at most 1430
            const Placement placement = turn_place(SceneIdx{scene}, day, position, start, end);

            ASSERT_TRUE(c->is_satisfied(p, s));  // the walk only keeps satisfied schedules
            Schedule after = s;
            ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
            const bool expected = c->is_satisfied(p, after);
            ASSERT_EQ(c->can_place(p, s, placement), expected)
                << "scene " << scene << " day " << day << " start " << start << " end " << end;
            if (expected) {
                ++allowed;
                s = std::move(after);
            } else {
                ++refused;
            }
        }
    }
    // Not a vacuous pass: both answers occur many times.
    EXPECT_GT(allowed, 500);
    EXPECT_GT(refused, 100);
}

// ---- DaylightWindow: a scene's slot inside the daylight of its day
// -------------------------------
//
// Five days (0..4). The calendar's sunrise and sunset, in minutes of the day:
//   days 0, 1, 2   sunrise 360 (06:00)  sunset 1200 (20:00)
//   day 3          sunrise 390 (06:30)  sunset 1170 (19:30)
//   day 4          no data
// A rule {after, before} allows a slot [start, end) on a day with sunrise R and sunset S exactly
// when
//   start >= R + after   and   end <= S - before        (both ends inclusive).
// Locations: L1 has no rule; L2 has the rule {15, 15}. Every scene lasts 60 minutes; slots below
// are written as [start, end).
//   D  at L1, rule {30, 60}    days 0..2: allowed start >= 390, end <= 1140
//                              day 3:     allowed start >= 420, end <= 1110
//   F  at L1, no rule          always fine, whatever the day has
//   E  at L2, no scene rule    days 0..2: location rule: start >= 375, end <= 1185
//                              day 3:     start >= 405, end <= 1155
//   B  at L2, rule {0, 0}      days 0..2: scene rule start >= 360, end <= 1200 AND the location
//   rule
//                              above, so in effect start >= 375, end <= 1185
//   Z  at L1, rule {600, 600}  days 0..2: start >= 960 but end <= 600: no slot can satisfy it
namespace {

constexpr SceneIdx kDayD{0};
constexpr SceneIdx kDayF{1};
constexpr SceneIdx kDayE{2};
constexpr SceneIdx kDayB{3};
constexpr SceneIdx kDayZ{4};

std::string day_scene(const std::string& id, const std::string& location,
                      const std::string& daylight) {
    return R"({ "id": ")" + id + R"(", "location_id": ")" + location +
           R"(", "actor_ids": ["A1"], "page_eighths": 8, "interior_exterior": "EXTERIOR",)"
           R"( "day_night": "DAY", "duration_minutes": 60, "priority": 1)" +
           (daylight.empty() ? "" : R"(, "daylight": )" + daylight) + " }";
}

ProblemInstance daylight_problem() {
    const std::string json =
        R"({
  "day_count": 5,
  "production_calendar": {
    "day_zero_weekday": "MONDAY",
    "daylight_periods": [
      { "start_day": 0, "end_day": 3, "sunrise_minute": 360, "sunset_minute": 1200 },
      { "start_day": 3, "end_day": 4, "sunrise_minute": 390, "sunset_minute": 1170 }
    ]
  },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 5 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 5 } ],
      "daylight": { "minutes_after_sunrise": 15, "minutes_before_sunset": 15 } }
  ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 5 } ] } ],
  "scenes": [ )" +
        day_scene("D", "L1", R"({ "minutes_after_sunrise": 30, "minutes_before_sunset": 60 })") +
        ", " + day_scene("F", "L1", "") + ", " + day_scene("E", "L2", "") + ", " +
        day_scene("B", "L2", R"({})") + ", " +
        day_scene("Z", "L1", R"({ "minutes_after_sunrise": 600, "minutes_before_sunset": 600 })") +
        R"( ]
})";
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSpec daylight_spec(const std::string& tag) {
    ConstraintSpec::Spec s;
    s.type = ConstraintType::DaylightWindow;
    s.params = NoParams{};
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

std::unique_ptr<HardConstraint> daylight_rule() { return make(daylight_spec("DAYLIGHT")); }

// True when `scene` alone, on `day` at [start, end), keeps the constraint satisfied.
bool daylight_ok(SceneIdx scene, int day, int start, int end) {
    const ProblemInstance p = daylight_problem();
    return daylight_rule()->is_satisfied(p, turn_schedule(p, {{scene, day, start, end}}));
}

}  // namespace

TEST(HardConstraintDaylightWindow, AStartExactlyAtSunrisePlusTheOffsetIsLegal) {
    // D on day 0: 360 + 30 = 390. [390, 450) starts exactly there; [389, 449) is one minute early.
    EXPECT_TRUE(daylight_ok(kDayD, 0, 390, 450));
    EXPECT_FALSE(daylight_ok(kDayD, 0, 389, 449));
}

TEST(HardConstraintDaylightWindow, AnEndExactlyAtSunsetMinusTheOffsetIsLegal) {
    // D on day 0: 1200 - 60 = 1140. [1080, 1140) ends exactly there; [1081, 1141) is one minute
    // late.
    EXPECT_TRUE(daylight_ok(kDayD, 0, 1080, 1140));
    EXPECT_FALSE(daylight_ok(kDayD, 0, 1081, 1141));
}

TEST(HardConstraintDaylightWindow, TheWindowIsTheOneOfTheScenesOwnDay) {
    // Day 3 has sunrise 390 and sunset 1170, so D may start at 390 + 30 = 420 and end by 1170 - 60
    // = 1110. [390, 450) fits day 0 but not day 3 (30 minutes early).
    EXPECT_TRUE(daylight_ok(kDayD, 0, 390, 450));
    EXPECT_FALSE(daylight_ok(kDayD, 3, 390, 450));
    EXPECT_TRUE(daylight_ok(kDayD, 3, 420, 480));
    EXPECT_FALSE(daylight_ok(kDayD, 3, 419, 479));
    EXPECT_TRUE(daylight_ok(kDayD, 3, 1050, 1110));
    EXPECT_FALSE(daylight_ok(kDayD, 3, 1051, 1111));
    // [1070, 1130) ends at 1130: late on day 3 (> 1110), on time on day 1 (<= 1140).
    EXPECT_FALSE(daylight_ok(kDayD, 3, 1070, 1130));
    EXPECT_TRUE(daylight_ok(kDayD, 1, 1070, 1130));
}

TEST(HardConstraintDaylightWindow, ASceneWithARuleOnADayWithNoDataIsAViolation) {
    // Day 4 has no sunrise or sunset: a rule cannot be checked, which is not the same as passing.
    EXPECT_FALSE(daylight_ok(kDayD, 4, 600, 660));
}

TEST(HardConstraintDaylightWindow, ASceneWithNoRuleAnywhereIsNeverBroken) {
    // F has no rule and L1 has none: any time on any day, with or without data, even [0, 1).
    EXPECT_TRUE(daylight_ok(kDayF, 0, 0, 1));
    EXPECT_TRUE(daylight_ok(kDayF, 2, 1380, 1440));
    EXPECT_TRUE(daylight_ok(kDayF, 4, 600, 660));
    const ProblemInstance p = daylight_problem();
    EXPECT_TRUE(
        daylight_rule()->is_satisfied(p, turn_schedule(p, {})));  // nothing placed, nothing broken
}

TEST(HardConstraintDaylightWindow, TheLocationsRuleAppliesToEverySceneThere) {
    // E has no rule of its own; L2's {15, 15}: 360 + 15 = 375 and 1200 - 15 = 1185.
    EXPECT_TRUE(daylight_ok(kDayE, 0, 375, 435));
    EXPECT_FALSE(daylight_ok(kDayE, 0, 374, 434));
    EXPECT_TRUE(daylight_ok(kDayE, 0, 1125, 1185));
    EXPECT_FALSE(daylight_ok(kDayE, 0, 1126, 1186));
    EXPECT_FALSE(daylight_ok(kDayE, 4, 600, 660));  // no data on day 4
}

TEST(HardConstraintDaylightWindow, TheScenesRuleAndTheLocationsRuleMustBothHold) {
    // B: scene rule [360, 1200], location rule [375, 1185].
    EXPECT_TRUE(daylight_ok(kDayB, 0, 375, 435));
    EXPECT_TRUE(daylight_ok(kDayB, 0, 1125, 1185));
    EXPECT_FALSE(daylight_ok(kDayB, 0, 360, 420));    // scene rule holds, location rule does not
    EXPECT_FALSE(daylight_ok(kDayB, 0, 1140, 1200));  // the same at the other end
    EXPECT_FALSE(daylight_ok(kDayB, 0, 350, 410));    // both fail
}

TEST(HardConstraintDaylightWindow, ARuleThatLeavesNoTimeAtAllIsAlwaysBroken) {
    // Z on day 0: start >= 360 + 600 = 960 and end <= 1200 - 600 = 600. No non-empty slot does
    // both.
    EXPECT_FALSE(daylight_ok(kDayZ, 0, 600, 660));
    EXPECT_FALSE(daylight_ok(kDayZ, 0, 960, 1020));
    EXPECT_FALSE(daylight_ok(kDayZ, 0, 0, 1440));
}

TEST(HardConstraintDaylightWindow, EachSlotIsJudgedOnItsOwn) {
    const ProblemInstance p = daylight_problem();
    // D at [390, 450) on day 0 is fine; adding E at [374, 434) on day 0 breaks the schedule, and
    // the breach is E's alone.
    const Schedule bad = turn_schedule(p, {{kDayD, 0, 390, 450}, {kDayE, 0, 374, 434}});
    EXPECT_FALSE(daylight_rule()->is_satisfied(p, bad));
    const std::string text = daylight_rule()->explain(p, bad);
    EXPECT_NE(text.find("scene E"), std::string::npos) << text;
    EXPECT_EQ(text.find("scene D"), std::string::npos) << text;
}

TEST(HardConstraintDaylightWindow, ExplainNamesTheSceneTheDayTheSlotAndTheWindow) {
    const ProblemInstance p = daylight_problem();
    const std::string late = daylight_rule()->explain(p, turn_schedule(p, {{kDayD, 2, 389, 449}}));
    // D on day 2: window from 360 + 30 = 390 to 1200 - 60 = 1140; the slot starts at 389.
    EXPECT_EQ(
        late,
        "DAYLIGHT [DAYLIGHT_WINDOW]: A scene with a daylight rule, its own or its location's, "
        "must start no earlier than sunrise plus the first offset and end no later than "
        "sunset minus the second, on the day it is shot; a day with no sunrise and sunset "
        "data cannot satisfy such a rule. Violated: scene D on day 2: shot from 389 to 449, "
        "but its own daylight rule allows it only from 390 to 1140 (sunrise 360 plus 30, "
        "sunset 1200 minus 60).");
    const std::string location =
        daylight_rule()->explain(p, turn_schedule(p, {{kDayE, 0, 374, 434}}));
    EXPECT_NE(location.find("scene E on day 0: shot from 374 to 434, but the daylight rule of "
                            "location L2 allows it only from 375 to 1185 (sunrise 360 plus 15, "
                            "sunset 1200 minus 15)"),
              std::string::npos)
        << location;
}

TEST(HardConstraintDaylightWindow, ExplainSaysWhenADayHasNoData) {
    const ProblemInstance p = daylight_problem();
    const std::string text = daylight_rule()->explain(p, turn_schedule(p, {{kDayD, 4, 600, 660}}));
    EXPECT_NE(text.find("Violated: scene D on day 4: has a daylight rule, but the calendar has no "
                        "sunrise and sunset for that day."),
              std::string::npos)
        << text;
}

TEST(HardConstraintDaylightWindow, ExplainSaysWhenTheRuleLeavesNoTime) {
    const ProblemInstance p = daylight_problem();
    const std::string text = daylight_rule()->explain(p, turn_schedule(p, {{kDayZ, 0, 600, 660}}));
    // From 960 to 600 is empty.
    EXPECT_NE(text.find("scene Z on day 0: shot from 600 to 660, but its own daylight rule leaves "
                        "no time that day (from 960 to 600; sunrise 360 plus 600, sunset 1200 "
                        "minus 600)"),
              std::string::npos)
        << text;
}

TEST(HardConstraintDaylightWindow, ExplainNamesEachRuleThatIsBroken) {
    const ProblemInstance p = daylight_problem();
    // B at [350, 410): breaks the scene's own rule (start 350 < 360) and the location's (< 375).
    const std::string text = daylight_rule()->explain(p, turn_schedule(p, {{kDayB, 0, 350, 410}}));
    EXPECT_NE(text.find("its own daylight rule allows it only from 360 to 1200"), std::string::npos)
        << text;
    EXPECT_NE(text.find("the daylight rule of location L2 allows it only from 375 to 1185"),
              std::string::npos)
        << text;
}

TEST(HardConstraintDaylightWindow, ExplainSaysSatisfiedForAGoodSchedule) {
    const ProblemInstance p = daylight_problem();
    const std::string text = daylight_rule()->explain(p, turn_schedule(p, {{kDayD, 0, 390, 450}}));
    ASSERT_GE(text.size(), 11U);
    EXPECT_EQ(text.substr(text.size() - 11), " Satisfied.") << text;
}

TEST(HardConstraintDaylightWindow, IsInTheRegistryAndCarriesItsTagAndType) {
    const auto c = daylight_rule();
    EXPECT_EQ(c->tag(), "DAYLIGHT");
    EXPECT_EQ(c->type(), ConstraintType::DaylightWindow);
    ConstraintSet set;
    ASSERT_TRUE(set.add(daylight_spec("DAYLIGHT")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
}

TEST(HardConstraintDaylightWindow, CanPlaceAnswersForTheSlotItIsGiven) {
    const ProblemInstance p = daylight_problem();
    const auto c = daylight_rule();
    const Schedule s = turn_schedule(p, {{kDayF, 0, 0, 60}});
    EXPECT_TRUE(c->can_place(p, s, turn_place(kDayD, 0, 0, 390, 450)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kDayD, 0, 0, 389, 449)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kDayD, 3, 0, 390, 450)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kDayD, 4, 0, 600, 660)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kDayF, 4, 0, 0, 1)));  // F is already placed
}

// can_place(S, p) must equal is_satisfied(S + p) whenever S is satisfied. A seeded walk like the
// turnaround one: random scene, day, position and slot; both answers occur many times.
TEST(HardConstraintDaylightWindow, CanPlaceAgreesWithIsSatisfiedOnRandomPlacements) {
    const ProblemInstance p = daylight_problem();
    const auto c = daylight_rule();
    std::mt19937_64 rng{20261205};
    int allowed = 0;
    int refused = 0;
    for (int round = 0; round < 600; ++round) {
        Schedule s = turn_schedule(p, {});
        for (int step = 0; step < 8; ++step) {
            const int scene = static_cast<int>(rng() % static_cast<std::uint64_t>(p.scene_count()));
            if (s.is_scheduled(SceneIdx{scene})) {
                continue;
            }
            const int day = static_cast<int>(rng() % static_cast<std::uint64_t>(p.day_count()));
            const int slots = static_cast<int>(s.slots_of(DayIdx{day}).size());
            const int position = static_cast<int>(rng() % static_cast<std::uint64_t>(slots + 1));
            // Times cluster around the interesting minutes (the sunrise and sunset windows) so that
            // both sides of every boundary are hit.
            const int start =
                340 + static_cast<int>(rng() % 100U) + 700 * static_cast<int>(rng() % 2U);
            const int end = start + 60;
            const Placement placement = turn_place(SceneIdx{scene}, day, position, start, end);

            ASSERT_TRUE(c->is_satisfied(p, s));  // the walk only keeps satisfied schedules
            Schedule after = s;
            ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
            const bool expected = c->is_satisfied(p, after);
            ASSERT_EQ(c->can_place(p, s, placement), expected)
                << "scene " << scene << " day " << day << " start " << start << " end " << end;
            if (expected) {
                ++allowed;
                s = std::move(after);
            } else {
                ++refused;
            }
        }
    }
    EXPECT_GT(allowed, 300);
    EXPECT_GT(refused, 300);
}

// ---- PermitRestrictions: a scene shot only on permitted dates and inside permitted hours
// ------------------
//
// Six days (0..5). Every location is available every day; only the permits differ. A permit
// restricts, so an empty list means no restriction on that axis. A slot [start, end) on day d at a
// location is legal exactly when
//   (permitted dates are empty or d is in one of them)   and
//   (time windows are empty or [start, end) lies inside ONE window, adjacent windows being one).
// Locations:
//   L1  no permit at all
//   L2  dates {1, 2, 4}; windows [480, 720), [720, 1020) (adjacent: one window 480..1020) and
//       [1080, 1200)
//   L3  dates {2}; no windows (any time on day 2)
//   L4  no dates (any day); window [600, 900)
// One scene at each, A at L1, B at L2, C at L3, D at L4, each 60 minutes long.
namespace {

constexpr SceneIdx kPermA{0};
constexpr SceneIdx kPermB{1};
constexpr SceneIdx kPermC{2};
constexpr SceneIdx kPermD{3};

ProblemInstance permit_problem() {
    const std::string json = R"({
  "day_count": 6,
  "production_calendar": { "day_zero_weekday": "MONDAY" },
  "locations": [
    { "id": "L1", "availability": [ { "start_day": 0, "end_day": 6 } ] },
    { "id": "L2", "availability": [ { "start_day": 0, "end_day": 6 } ],
      "permit": {
        "permitted_dates": [ { "start_day": 1, "end_day": 3 }, { "start_day": 4, "end_day": 5 } ],
        "time_windows": [ { "start_minute": 480, "end_minute": 720 },
                          { "start_minute": 720, "end_minute": 1020 },
                          { "start_minute": 1080, "end_minute": 1200 } ] } },
    { "id": "L3", "availability": [ { "start_day": 0, "end_day": 6 } ],
      "permit": { "permitted_dates": [ { "start_day": 2, "end_day": 3 } ] } },
    { "id": "L4", "availability": [ { "start_day": 0, "end_day": 6 } ],
      "permit": { "time_windows": [ { "start_minute": 600, "end_minute": 900 } ] } }
  ],
  "actors": [ { "id": "A1", "availability": [ { "start_day": 0, "end_day": 6 } ] } ],
  "scenes": [ )" + day_scene("A", "L1", "") +
                             ", " + day_scene("B", "L2", "") + ", " + day_scene("C", "L3", "") +
                             ", " + day_scene("D", "L4", "") + R"( ]
})";
    Result<ProblemInstance> loaded = cuecut::engine::load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

ConstraintSpec permit_spec(const std::string& tag) {
    ConstraintSpec::Spec s;
    s.type = ConstraintType::PermitRestrictions;
    s.params = NoParams{};
    s.tag = tag;
    Result<ConstraintSpec> made = ConstraintSpec::create(std::move(s));
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

std::unique_ptr<HardConstraint> permit_rule() { return make(permit_spec("PERMIT")); }

// True when `scene` alone, on `day` at [start, end), keeps the constraint satisfied.
bool permit_ok(SceneIdx scene, int day, int start, int end) {
    const ProblemInstance p = permit_problem();
    return permit_rule()->is_satisfied(p, turn_schedule(p, {{scene, day, start, end}}));
}

}  // namespace

TEST(HardConstraintPermitRestrictions, ALocationWithNoPermitIsUnrestricted) {
    // A at L1: any day, any time, even the whole day.
    EXPECT_TRUE(permit_ok(kPermA, 0, 0, 1));
    EXPECT_TRUE(permit_ok(kPermA, 3, 0, 1440));
    EXPECT_TRUE(permit_ok(kPermA, 5, 1380, 1440));
}

TEST(HardConstraintPermitRestrictions, OnlyPermittedDatesAreLegal) {
    // B at L2 inside its hours (540..600): days 1, 2 and 4 are permitted; 0, 3 and 5 are not.
    EXPECT_FALSE(permit_ok(kPermB, 0, 540, 600));
    EXPECT_TRUE(permit_ok(kPermB, 1, 540, 600));
    EXPECT_TRUE(permit_ok(kPermB, 2, 540, 600));
    EXPECT_FALSE(permit_ok(kPermB, 3, 540, 600));  // the gap between {1, 2} and {4}
    EXPECT_TRUE(permit_ok(kPermB, 4, 540, 600));
    EXPECT_FALSE(permit_ok(kPermB, 5, 540, 600));
}

TEST(HardConstraintPermitRestrictions, EmptyDatesMeanEveryDayIsPermitted) {
    // D at L4 has a window but no dates: day 0 and day 5 both fine inside [600, 900).
    EXPECT_TRUE(permit_ok(kPermD, 0, 600, 660));
    EXPECT_TRUE(permit_ok(kPermD, 5, 600, 660));
}

TEST(HardConstraintPermitRestrictions, EmptyWindowsMeanAnyTimeOfDay) {
    // C at L3 has date {2} and no windows: the whole of day 2, nothing on other days.
    EXPECT_TRUE(permit_ok(kPermC, 2, 0, 1440));
    EXPECT_TRUE(permit_ok(kPermC, 2, 1380, 1440));
    EXPECT_FALSE(permit_ok(kPermC, 1, 600, 660));
    EXPECT_FALSE(permit_ok(kPermC, 3, 600, 660));
}

TEST(HardConstraintPermitRestrictions, AStartExactlyAtTheWindowStartIsLegal) {
    // D at L4 window [600, 900): [600, 660) starts exactly at 600; [599, 659) is one minute early.
    EXPECT_TRUE(permit_ok(kPermD, 0, 600, 660));
    EXPECT_FALSE(permit_ok(kPermD, 0, 599, 659));
    // B on day 1, first window starts at 480.
    EXPECT_TRUE(permit_ok(kPermB, 1, 480, 540));
    EXPECT_FALSE(permit_ok(kPermB, 1, 479, 539));
}

TEST(HardConstraintPermitRestrictions, AnEndExactlyAtTheWindowEndIsLegal) {
    // D at L4: [840, 900) ends exactly at 900; [841, 901) is one minute late.
    EXPECT_TRUE(permit_ok(kPermD, 0, 840, 900));
    EXPECT_FALSE(permit_ok(kPermD, 0, 841, 901));
    // B on day 1, last window ends at 1200: [1140, 1200) legal, [1140, 1201) not.
    EXPECT_TRUE(permit_ok(kPermB, 1, 1140, 1200));
    EXPECT_FALSE(permit_ok(kPermB, 1, 1140, 1201));
}

TEST(HardConstraintPermitRestrictions, ASlotMustFitInsideOneWindow) {
    // B's windows 480..1020 (two adjacent ones joined) and 1080..1200 with a gap 1020..1080.
    EXPECT_TRUE(permit_ok(kPermB, 1, 700, 760));     // crosses the join at 720: still one window
    EXPECT_TRUE(permit_ok(kPermB, 1, 960, 1020));    // ends exactly where the first window ends
    EXPECT_FALSE(permit_ok(kPermB, 1, 1000, 1100));  // spans the gap 1020..1080
    EXPECT_FALSE(permit_ok(kPermB, 1, 1021, 1081));  // starts in the gap
    EXPECT_TRUE(permit_ok(kPermB, 1, 1080, 1140));   // second window
    EXPECT_FALSE(permit_ok(kPermB, 1, 400, 500));    // starts before the first window
}

TEST(HardConstraintPermitRestrictions, ADayOutsideThePermitIsBrokenWhateverTheHour) {
    // B on day 3 at an hour inside every window is still broken: the date axis is separate.
    EXPECT_FALSE(permit_ok(kPermB, 3, 480, 540));
    EXPECT_FALSE(permit_ok(kPermB, 3, 1140, 1200));
}

TEST(HardConstraintPermitRestrictions, NothingPlacedNothingBroken) {
    const ProblemInstance p = permit_problem();
    EXPECT_TRUE(permit_rule()->is_satisfied(p, turn_schedule(p, {})));
}

TEST(HardConstraintPermitRestrictions, EachSlotIsJudgedOnItsOwn) {
    const ProblemInstance p = permit_problem();
    // D [600, 660) is fine; adding B on day 0 (not permitted) breaks the schedule, B's alone.
    const Schedule bad = turn_schedule(p, {{kPermD, 0, 600, 660}, {kPermB, 0, 540, 600}});
    EXPECT_FALSE(permit_rule()->is_satisfied(p, bad));
    const std::string text = permit_rule()->explain(p, bad);
    EXPECT_NE(text.find("scene B"), std::string::npos) << text;
    EXPECT_EQ(text.find("scene D"), std::string::npos) << text;
}

TEST(HardConstraintPermitRestrictions, ExplainNamesTheSceneTheDayAndTheLocationForADate) {
    const ProblemInstance p = permit_problem();
    const std::string text = permit_rule()->explain(p, turn_schedule(p, {{kPermB, 3, 540, 600}}));
    EXPECT_EQ(text,
              "PERMIT [PERMIT_RESTRICTIONS]: A scene may be shot at a location only on a day its "
              "permit allows and inside one of its permitted time windows; a permit with no "
              "dates, or no windows, does not restrict that. Violated: scene B on day 3: "
              "location L2 has a permit that does not allow shooting on that day.");
}

TEST(HardConstraintPermitRestrictions, ExplainNamesTheSlotAndThePermittedHoursForATime) {
    const ProblemInstance p = permit_problem();
    const std::string text = permit_rule()->explain(p, turn_schedule(p, {{kPermD, 1, 599, 659}}));
    EXPECT_NE(text.find("Violated: scene D on day 1: shot from 599 to 659, but the permit of "
                        "location L4 allows shooting only 600 to 900."),
              std::string::npos)
        << text;
}

TEST(HardConstraintPermitRestrictions, ExplainReportsADayAndNotTheHoursOnTopOfIt) {
    const ProblemInstance p = permit_problem();
    // B on day 0 at 400..460 is wrong on both axes: one breach, the date.
    const std::string text = permit_rule()->explain(p, turn_schedule(p, {{kPermB, 0, 400, 460}}));
    EXPECT_NE(text.find("does not allow shooting on that day"), std::string::npos) << text;
    EXPECT_EQ(text.find("shot from"), std::string::npos) << text;
}

TEST(HardConstraintPermitRestrictions, ExplainSaysSatisfiedForAGoodSchedule) {
    const ProblemInstance p = permit_problem();
    const std::string text = permit_rule()->explain(p, turn_schedule(p, {{kPermB, 1, 480, 540}}));
    ASSERT_GE(text.size(), 11U);
    EXPECT_EQ(text.substr(text.size() - 11), " Satisfied.") << text;
}

TEST(HardConstraintPermitRestrictions, IsInTheRegistryAndCarriesItsTagAndType) {
    const auto c = permit_rule();
    EXPECT_EQ(c->tag(), "PERMIT");
    EXPECT_EQ(c->type(), ConstraintType::PermitRestrictions);
    ConstraintSet set;
    ASSERT_TRUE(set.add(permit_spec("PERMIT")).ok());
    const Result<HardConstraintRegistry> built = HardConstraintRegistry::from_constraints(set);
    ASSERT_TRUE(built.ok()) << built.status().to_string();
}

TEST(HardConstraintPermitRestrictions, CanPlaceAnswersForTheSlotItIsGiven) {
    const ProblemInstance p = permit_problem();
    const auto c = permit_rule();
    const Schedule s = turn_schedule(p, {{kPermA, 0, 0, 60}});
    EXPECT_TRUE(c->can_place(p, s, turn_place(kPermD, 0, 0, 600, 660)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kPermD, 0, 0, 599, 659)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kPermB, 0, 0, 540, 600)));
    EXPECT_TRUE(c->can_place(p, s, turn_place(kPermB, 1, 0, 540, 600)));
    EXPECT_FALSE(c->can_place(p, s, turn_place(kPermA, 1, 0, 0, 60)));  // A is already placed
}

// can_place(S, p) must equal is_satisfied(S + p) whenever S is satisfied. A seeded walk: random
// scene, day, position and slot, times clustered around the window edges so both sides of every
// boundary are hit.
TEST(HardConstraintPermitRestrictions, CanPlaceAgreesWithIsSatisfiedOnRandomPlacements) {
    const ProblemInstance p = permit_problem();
    const auto c = permit_rule();
    std::mt19937_64 rng{20261206};
    int allowed = 0;
    int refused = 0;
    for (int round = 0; round < 600; ++round) {
        Schedule s = turn_schedule(p, {});
        for (int step = 0; step < 6; ++step) {
            const int scene = static_cast<int>(rng() % static_cast<std::uint64_t>(p.scene_count()));
            if (s.is_scheduled(SceneIdx{scene})) {
                continue;
            }
            const int day = static_cast<int>(rng() % static_cast<std::uint64_t>(p.day_count()));
            const int slots = static_cast<int>(s.slots_of(DayIdx{day}).size());
            const int position = static_cast<int>(rng() % static_cast<std::uint64_t>(slots + 1));
            // 470..569, 590..689 and so on up to 1170..1269: around 480, 600, 900, 1020, 1080,
            // 1200.
            const int start =
                470 + static_cast<int>(rng() % 6U) * 140 + static_cast<int>(rng() % 100U);
            const int end = start + 60;
            const Placement placement = turn_place(SceneIdx{scene}, day, position, start, end);

            ASSERT_TRUE(c->is_satisfied(p, s));  // the walk only keeps satisfied schedules
            Schedule after = s;
            ASSERT_TRUE(after.add_scene(placement.day, position, placement.slot).ok());
            const bool expected = c->is_satisfied(p, after);
            ASSERT_EQ(c->can_place(p, s, placement), expected)
                << "scene " << scene << " day " << day << " start " << start << " end " << end;
            if (expected) {
                ++allowed;
                s = std::move(after);
            } else {
                ++refused;
            }
        }
    }
    EXPECT_GT(allowed, 300);
    EXPECT_GT(refused, 300);
}
