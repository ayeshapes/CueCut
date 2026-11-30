#include "cuecut/engine/problem_instance.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using cuecut::engine::Actor;
using cuecut::engine::ActorIdx;
using cuecut::engine::DayIdx;
using cuecut::engine::DayRange;
using cuecut::engine::DynamicBitset;
using cuecut::engine::ExceptionalWorkingDay;
using cuecut::engine::Location;
using cuecut::engine::LocationIdx;
using cuecut::engine::make_interval;
using cuecut::engine::ProblemInstance;
using cuecut::engine::ProductionCalendar;
using cuecut::engine::Result;
using cuecut::engine::Scene;
using cuecut::engine::SceneIdx;
using cuecut::engine::Status;
using cuecut::engine::StatusCode;

namespace {

DayRange days(int start, int end) { return DayRange::create(DayIdx{start}, DayIdx{end}).value(); }

Actor actor(std::string id, std::vector<DayRange> availability) {
    Actor::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = std::move(availability);
    return Actor::create(std::move(spec)).value();
}

Location location(std::string id, std::vector<DayRange> availability) {
    Location::Spec spec;
    spec.external_id = std::move(id);
    spec.availability = std::move(availability);
    return Location::create(std::move(spec)).value();
}

// A calendar with no weekly hours and no exceptional days: nothing is a working day.
ProductionCalendar idle_calendar() {
    return ProductionCalendar::create(ProductionCalendar::Spec{}).value();
}

Scene scene(std::string id, const std::vector<int>& actors = {}) {
    Scene result;
    result.external_id = std::move(id);
    result.location = LocationIdx{0};
    for (const int index : actors) {
        result.actors.emplace_back(index);
    }
    result.duration_minutes = 60;
    return result;
}

// A problem over `day_count` days with one location and one actor (index 0) who is
// available on every one of them; tests add scenes and further actors.
ProblemInstance::Spec problem(int day_count, std::vector<Scene> scenes) {
    return ProblemInstance::Spec{std::move(scenes),
                                 {actor("A-always", {days(0, day_count)})},
                                 {location("L-1", {days(0, day_count)})},
                                 idle_calendar(),
                                 day_count};
}

// The set days of a domain, ascending.
std::vector<int> set_days(const DynamicBitset& domain) {
    std::vector<int> result;
    domain.for_each_set_bit(
        [&result](std::size_t day) { result.push_back(static_cast<int>(day)); });
    return result;
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// The build must fail with `code`, and the context must mention every one of `parts`.
void expect_rejected(ProblemInstance::Spec spec, StatusCode code,
                     const std::vector<std::string>& parts) {
    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    const Status& status = result.status();
    EXPECT_EQ(status.code(), code) << status.to_string();
    const std::string context = status.context().value_or("");
    for (const std::string& part : parts) {
        EXPECT_TRUE(contains(context, part)) << "missing '" << part << "' in: " << context;
    }
}

}  // namespace

TEST(ProblemInstance, ComputesTheFeasibleDaysOfThreeScenes) {
    // Horizon: 10 days, 0..9. Ranges are half-open.
    //   A0 available {0,4} {6,10}  = 0 1 2 3 . . 6 7 8 9
    //   A1 available {2,8}         = . . 2 3 4 5 6 7 . .
    //
    // S-1: actors A0, A1; permitted {1,9}; prohibited {3,4}.
    //   permitted               1 2 3 4 5 6 7 8
    //   minus prohibited (3)    1 2 4 5 6 7 8
    //   and A0                  1 2 6 7 8
    //   and A1                  2 6 7
    //
    // S-2: actor A1; no permitted list (any day); prohibited {4,6}.
    //   all minus prohibited    0 1 2 3 6 7 8 9
    //   and A1                  2 3 6 7
    //
    // S-3: actor A0; permitted {2,5} {7,12}; nothing prohibited.
    //   permitted within 0..9   2 3 4 7 8 9
    //   and A0                  2 3 7 8 9
    Scene s1 = scene("S-1", {0, 1});
    s1.date_restrictions.permitted = {days(1, 9)};
    s1.date_restrictions.prohibited = {days(3, 4)};
    Scene s2 = scene("S-2", {1});
    s2.date_restrictions.prohibited = {days(4, 6)};
    Scene s3 = scene("S-3", {0});
    s3.date_restrictions.permitted = {days(2, 5), days(7, 12)};

    ProblemInstance::Spec spec = problem(10, {s1, s2, s3});
    spec.actors = {actor("A0", {days(0, 4), days(6, 10)}), actor("A1", {days(2, 8)})};

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    const ProblemInstance& instance = result.value();

    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(instance.domain(SceneIdx{i}).size(), 10U) << "scene " << i;
    }
    EXPECT_EQ(set_days(instance.domain(SceneIdx{0})), (std::vector<int>{2, 6, 7}));
    EXPECT_EQ(set_days(instance.domain(SceneIdx{1})), (std::vector<int>{2, 3, 6, 7}));
    EXPECT_EQ(set_days(instance.domain(SceneIdx{2})), (std::vector<int>{2, 3, 7, 8, 9}));
}

TEST(ProblemInstance, LetsProhibitedWinOverPermitted) {
    // permitted {2,6} = 2 3 4 5; prohibited {3,5} = 3 4; left: 2 5.
    Scene s = scene("S-1", {0});
    s.date_restrictions.permitted = {days(2, 6)};
    s.date_restrictions.prohibited = {days(3, 5)};

    const Result<ProblemInstance> result = ProblemInstance::create(problem(8, {s}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{0})), (std::vector<int>{2, 5}));
}

TEST(ProblemInstance, ReportsASceneWhoseEveryPermittedDayIsProhibited) {
    // permitted 2 3; prohibited 2 3; left: nothing.
    Scene s = scene("S-9", {0});
    s.date_restrictions.permitted = {days(2, 4)};
    s.date_restrictions.prohibited = {days(2, 4)};

    expect_rejected(problem(8, {s}), StatusCode::Infeasible, {"S-9"});
}

TEST(ProblemInstance, LimitsASceneWithoutActorsOnlyByItsDateRestrictions) {
    // 5 days 0..4, prohibited {1,3} = 1 2; left: 0 3 4.
    Scene s = scene("S-1");
    s.date_restrictions.prohibited = {days(1, 3)};

    const Result<ProblemInstance> result = ProblemInstance::create(problem(5, {s}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{0})), (std::vector<int>{0, 3, 4}));
}

TEST(ProblemInstance, ClipsRangesToTheHorizonAcrossWordBoundaries) {
    // 130 days 0..129 (three 64-bit words). Availability {63,66} {128,200}:
    // 63 64 65, then 128 129 (130..199 are past the horizon).
    ProblemInstance::Spec spec = problem(130, {scene("S-1", {0})});
    spec.actors = {actor("A0", {days(63, 66), days(128, 200)})};

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(result.value().domain(SceneIdx{0}).size(), 130U);
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{0})),
              (std::vector<int>{63, 64, 65, 128, 129}));
}

// Scope of M1-16: only date restrictions and actor availability narrow a domain.
// The calendar (no working days at all here), actor contracts and location
// availability are applied elsewhere (docs/specs/problem-instance.md).
TEST(ProblemInstance, IgnoresCalendarContractAndLocationInDomains) {
    Actor::Spec contracted;
    contracted.external_id = "A0";
    contracted.availability = {days(0, 3)};
    contracted.contract_start = DayIdx{2};
    contracted.contract_stop = DayIdx{2};

    ProblemInstance::Spec spec = problem(3, {scene("S-1", {0})});
    spec.actors = {Actor::create(std::move(contracted)).value()};
    spec.locations = {location("L-never", {})};

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{0})), (std::vector<int>{0, 1, 2}));
}

TEST(ProblemInstance, TreatsEmptyActorAvailabilityAsNeverAvailable) {
    // Actor 0 is always available, actor 1 never: the intersection is empty.
    ProblemInstance::Spec spec = problem(10, {scene("S-1", {0, 1})});
    spec.actors.push_back(actor("A-never", {}));

    expect_rejected(std::move(spec), StatusCode::Infeasible, {"S-1"});
}

TEST(ProblemInstance, NamesTheSceneWithAnEmptyDomain) {
    // S-ok: any of days 0..4. S-late: permitted {7,9} lies past the 5-day horizon.
    Scene late = scene("S-late", {0});
    late.date_restrictions.permitted = {days(7, 9)};

    const Result<ProblemInstance> result =
        ProblemInstance::create(problem(5, {scene("S-ok", {0}), late}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Infeasible);
    EXPECT_EQ(result.status().message(), "scene has no feasible day");
    EXPECT_EQ(result.status().context(), "problem instance: scenes S-late");
}

TEST(ProblemInstance, NamesEverySceneWithAnEmptyDomainInOrder) {
    // S-2 and S-4 need the never-available actor 1; S-1 and S-3 do not.
    ProblemInstance::Spec spec =
        problem(5, {scene("S-1", {0}), scene("S-2", {1}), scene("S-3"), scene("S-4", {0, 1})});
    spec.actors.push_back(actor("A-never", {}));

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().context(), "problem instance: scenes S-2, S-4");
}

TEST(ProblemInstance, ReportsEverySceneWhenTheHorizonHasNoDays) {
    expect_rejected(problem(0, {scene("S-1"), scene("S-2")}), StatusCode::Infeasible,
                    {"S-1", "S-2"});
}

TEST(ProblemInstance, AcceptsAProblemWithoutScenes) {
    const Result<ProblemInstance> result = ProblemInstance::create(problem(0, {}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(result.value().scene_count(), 0);
    EXPECT_EQ(result.value().day_count(), 0);
}

TEST(ProblemInstance, KeepsItsInputsInIndexOrder) {
    const Result<ProblemInstance> result =
        ProblemInstance::create(problem(4, {scene("S-1"), scene("S-2", {0})}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    const ProblemInstance& instance = result.value();
    EXPECT_EQ(instance.day_count(), 4);
    EXPECT_EQ(instance.scene_count(), 2);
    ASSERT_EQ(instance.scenes().size(), 2U);
    EXPECT_EQ(instance.scenes()[0].external_id, "S-1");
    EXPECT_EQ(instance.scenes()[1].external_id, "S-2");
    ASSERT_EQ(instance.actors().size(), 1U);
    EXPECT_EQ(instance.actors()[0].external_id(), "A-always");
    ASSERT_EQ(instance.locations().size(), 1U);
    EXPECT_EQ(instance.locations()[0].external_id(), "L-1");
    EXPECT_FALSE(instance.calendar().is_working_day(DayIdx{0}));
}

TEST(ProblemInstance, RejectsANegativeDayCount) {
    ProblemInstance::Spec spec = problem(1, {});
    spec.day_count = -1;
    expect_rejected(std::move(spec), StatusCode::InvalidArgument, {"day_count=-1"});
}

TEST(ProblemInstance, RejectsASceneThatFailsItsOwnValidation) {
    Scene s = scene("S-1");
    s.duration_minutes = 0;
    expect_rejected(problem(5, {s}), StatusCode::InvalidArgument, {"S-1", "duration_minutes=0"});
}

TEST(ProblemInstance, RejectsAnUnknownLocation) {
    Scene s = scene("S-1");
    s.location = LocationIdx{1};  // only location 0 exists
    expect_rejected(problem(5, {s}), StatusCode::NotFound, {"S-1", "location=1"});
}

TEST(ProblemInstance, RejectsAnUnknownActor) {
    // only actor 0 exists
    expect_rejected(problem(5, {scene("S-1", {0, 1})}), StatusCode::NotFound, {"S-1", "actor=1"});
}

TEST(ProblemInstance, RejectsADependencyOnASceneThatDoesNotExist) {
    Scene s = scene("S-1");
    s.dependencies = {SceneIdx{1}};  // only scene 0 exists
    expect_rejected(problem(5, {s}), StatusCode::NotFound, {"S-1", "dependency=1"});
}

TEST(ProblemInstance, RejectsASelfDependency) {
    Scene s = scene("S-2");
    s.dependencies = {SceneIdx{1}};
    expect_rejected(problem(5, {scene("S-1"), s}), StatusCode::InvalidArgument,
                    {"S-2", "dependency=1"});
}

TEST(ProblemInstance, RejectsADependencyCycleAndNamesItsScenes) {
    // dependencies list what must be shot first: A needs C, B needs A, C needs B,
    // so the shooting order would be A, B, C, A. S-D only follows the cycle.
    Scene a = scene("S-A");
    a.dependencies = {SceneIdx{2}};
    Scene b = scene("S-B");
    b.dependencies = {SceneIdx{0}};
    Scene c = scene("S-C");
    c.dependencies = {SceneIdx{1}};
    Scene d = scene("S-D");
    d.dependencies = {SceneIdx{2}};

    const Result<ProblemInstance> result = ProblemInstance::create(problem(5, {a, b, c, d}));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Infeasible);
    EXPECT_EQ(result.status().message(), "scene dependencies form a cycle");
    EXPECT_EQ(result.status().context(), "problem instance: cycle S-A -> S-B -> S-C -> S-A");
}

TEST(ProblemInstance, AcceptsAcyclicDependencies) {
    // A diamond: 1 and 2 follow 0, and 3 follows both.
    Scene b = scene("S-2");
    b.dependencies = {SceneIdx{0}};
    Scene c = scene("S-3");
    c.dependencies = {SceneIdx{0}};
    Scene d = scene("S-4");
    d.dependencies = {SceneIdx{1}, SceneIdx{2}};

    const Result<ProblemInstance> result =
        ProblemInstance::create(problem(5, {scene("S-1"), b, c, d}));
    EXPECT_TRUE(result.ok()) << result.status().to_string();
}

TEST(ProblemInstance, ReportsADependencyErrorBeforeAnEmptyDomain) {
    // Scene 0 has no feasible day AND scene 1 depends on a missing scene.
    ProblemInstance::Spec spec = problem(5, {scene("S-1", {1}), scene("S-2")});
    spec.actors.push_back(actor("A-never", {}));
    spec.scenes[1].dependencies = {SceneIdx{7}};

    expect_rejected(std::move(spec), StatusCode::NotFound, {"S-2", "dependency=7"});
}

// ---- Boundaries of the horizon ----

TEST(ProblemInstance, IncludesTheLastDayOfTheHorizonAndNotThePastTheEndDay) {
    // 10 days, 0..9. Ranges are half-open: {9,10} is day 9 (the last day), {10,11} is day 10
    // (one past the end).
    Scene last = scene("S-last", {0});
    last.date_restrictions.permitted = {days(9, 10)};

    const Result<ProblemInstance> built = ProblemInstance::create(problem(10, {last}));
    ASSERT_TRUE(built.ok()) << built.status().to_string();
    EXPECT_EQ(set_days(built.value().domain(SceneIdx{0})), (std::vector<int>{9}));

    Scene past = scene("S-past", {0});
    past.date_restrictions.permitted = {days(10, 11)};
    expect_rejected(problem(10, {past}), StatusCode::Infeasible, {"S-past"});
}

TEST(ProblemInstance, HandlesAOneDayHorizon) {
    const Result<ProblemInstance> result = ProblemInstance::create(problem(1, {scene("S-1", {0})}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_EQ(result.value().domain(SceneIdx{0}).size(), 1U);
    EXPECT_EQ(set_days(result.value().domain(SceneIdx{0})), (std::vector<int>{0}));
}

TEST(ProblemInstance, FillsAHorizonOfExactlyOneBitsetWord) {
    // 64 days are exactly one 64-bit word: days 0..63, availability {0,64} = all 64 of them.
    const Result<ProblemInstance> result =
        ProblemInstance::create(problem(64, {scene("S-1", {0})}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    const std::vector<int> all = set_days(result.value().domain(SceneIdx{0}));
    ASSERT_EQ(all.size(), 64U);
    EXPECT_EQ(all.front(), 0);
    EXPECT_EQ(all.back(), 63);
}

TEST(ProblemInstance, CarriesItsCalendar) {
    // Day 3 is the only working day: 09:00-15:00 = minutes [540, 900).
    ProductionCalendar::Spec calendar;
    calendar.exceptional_working_days = {
        ExceptionalWorkingDay{DayIdx{3}, make_interval(540, 900, "hours", false).value()}};
    ProblemInstance::Spec spec = problem(5, {scene("S-1")});
    spec.calendar = ProductionCalendar::create(std::move(calendar)).value();

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_TRUE(result.value().calendar().is_working_day(DayIdx{3}));
    EXPECT_FALSE(result.value().calendar().is_working_day(DayIdx{2}));
}

// ---- The first failing step is returned (docs/specs/problem-instance.md) ----

TEST(ProblemInstance, ReportsANegativeDayCountBeforeABadScene) {
    // Step 1 before step 2: the scene's duration is invalid too, but the horizon is reported.
    Scene bad = scene("S-1");
    bad.duration_minutes = 0;
    ProblemInstance::Spec spec = problem(1, {bad});
    spec.day_count = -1;
    expect_rejected(std::move(spec), StatusCode::InvalidArgument, {"day_count=-1"});
}

TEST(ProblemInstance, ChecksSceneByScenePassingOneSceneBeforeLookingAtTheNext) {
    // Scene 0 refers to a missing actor (NotFound); scene 1 has an invalid duration
    // (InvalidArgument). Scenes are checked in order, so scene 0's error comes first.
    Scene bad = scene("S-2");
    bad.duration_minutes = 0;
    expect_rejected(problem(5, {scene("S-1", {4}), bad}), StatusCode::NotFound, {"S-1", "actor=4"});
}

TEST(ProblemInstance, ReportsASceneValidationErrorBeforeItsOwnUnknownReference) {
    // One scene, both wrong: duration 0 and a location that does not exist.
    Scene s = scene("S-1");
    s.duration_minutes = 0;
    s.location = LocationIdx{3};
    expect_rejected(problem(5, {s}), StatusCode::InvalidArgument, {"S-1", "duration_minutes=0"});
}

TEST(ProblemInstance, ReportsADependencyCycleBeforeAnEmptyDomain) {
    // Step 3 before step 4: S-A and S-B depend on each other, and S-C has no feasible day
    // (actor 1 is never available). The cycle is what is reported.
    Scene a = scene("S-A");
    a.dependencies = {SceneIdx{1}};
    Scene b = scene("S-B");
    b.dependencies = {SceneIdx{0}};
    ProblemInstance::Spec spec = problem(5, {a, b, scene("S-C", {1})});
    spec.actors.push_back(actor("A-never", {}));

    const Result<ProblemInstance> result = ProblemInstance::create(std::move(spec));
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::Infeasible);
    EXPECT_EQ(result.status().message(), "scene dependencies form a cycle");
}

TEST(ProblemInstance, RejectsADependencyCycleOfTwoScenes) {
    // The shortest cycle: A needs B and B needs A.
    Scene a = scene("S-A");
    a.dependencies = {SceneIdx{1}};
    Scene b = scene("S-B");
    b.dependencies = {SceneIdx{0}};
    expect_rejected(problem(5, {a, b}), StatusCode::Infeasible, {"cycle", "S-A", "S-B"});
}

TEST(ProblemInstanceDeathTest, TerminatesOnADomainOfAnUnknownScene) {
    const Result<ProblemInstance> result = ProblemInstance::create(problem(5, {scene("S-1")}));
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_DEATH(static_cast<void>(result.value().domain(SceneIdx{1})), "");
    EXPECT_DEATH(static_cast<void>(result.value().domain(SceneIdx{})), "");
}
