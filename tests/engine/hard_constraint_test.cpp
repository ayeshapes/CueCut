#include "cuecut/engine/hard_constraint.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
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
    limit.type = ConstraintType::DailyHourLimit;
    limit.params = DailyHourLimitParams{600, 0};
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
        {ConstraintType::DailyHourLimit, DailyHourLimitParams{600, 0}},
        {ConstraintType::Turnaround, TurnaroundParams{660}},
        {ConstraintType::DaylightWindow, NoParams{}},
        {ConstraintType::PermitRestrictions, NoParams{}},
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
