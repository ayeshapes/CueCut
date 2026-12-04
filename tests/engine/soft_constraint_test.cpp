#include "cuecut/engine/soft_constraint.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "cuecut/engine/soft_profiles.hpp"

using namespace cuecut::engine;

namespace {

SceneIdx sc(int v) { return SceneIdx{v}; }
DayIdx dy(int v) { return DayIdx{v}; }

// The fixture problem: 4 days, locations LOC0 and LOC1, actors A0 and A1, and
//   S0: LOC0, {A0}      S1: LOC0, {A0, A1}      S2: LOC1, {A1}      S3: LOC0, {A0}
// Every actor and location is available on all 4 days; the calendar is a plain Monday-to-Friday
// 08:00-16:00 week. Only this helper depends on those choices.
ProblemInstance make_instance() {
    ProductionCalendar::Spec calendar;
    calendar.day_zero_weekday = Weekday::Monday;
    for (const Weekday weekday : {Weekday::Monday, Weekday::Tuesday, Weekday::Wednesday,
                                  Weekday::Thursday, Weekday::Friday}) {
        calendar.weekly_hours.push_back(
            WeekdayHours{weekday, Interval::create(Minute{480}, Minute{960}).value()});
    }
    calendar.overtime_limit_minutes = 120;
    const std::vector<DayRange> all_days = {DayRange::create(DayIdx{0}, DayIdx{4}).value()};
    ProblemInstance::Spec spec{
        {}, {}, {}, ProductionCalendar::create(std::move(calendar)).value(), 4};
    for (int i = 0; i < 2; ++i) {
        Location::Spec ls;
        ls.external_id = "LOC" + std::to_string(i);
        ls.availability = all_days;
        spec.locations.push_back(Location::create(std::move(ls)).value());
        Actor::Spec as;
        as.external_id = "A" + std::to_string(i);
        as.availability = all_days;
        spec.actors.push_back(Actor::create(std::move(as)).value());
    }
    const auto add_scene = [&](const char* id, int location, std::vector<int> actors) {
        Scene scene;
        scene.external_id = id;
        scene.location = LocationIdx{location};
        for (int a : actors) {
            scene.actors.push_back(ActorIdx{a});
        }
        scene.page_eighths = 8;
        scene.duration_minutes = 60;
        spec.scenes.push_back(std::move(scene));
    };
    add_scene("S0", 0, {0});
    add_scene("S1", 0, {0, 1});
    add_scene("S2", 1, {1});
    add_scene("S3", 0, {0});
    return ProblemInstance::create(std::move(spec)).value();
}

// placements: (day, scene, start_minute, end_minute); appended to the end of the day.
Schedule make_schedule(const std::vector<std::tuple<int, int, int, int>>& placements) {
    Schedule s = Schedule::create(4, 4).value();
    for (const auto& [day, scene, start, end] : placements) {
        const auto position = static_cast<std::int32_t>(s.slots_of(dy(day)).size());
        const Status st = s.add_scene(dy(day), position, Slot{sc(scene), start, end, false});
        EXPECT_TRUE(st.ok()) << st.to_string();
    }
    return s;
}

std::int64_t raw(SoftKind kind, const Schedule& s, const ProblemInstance& p) {
    const Result<PenaltyTotal> r = make_soft_constraint(kind)->evaluate(s, p);
    EXPECT_TRUE(r.ok()) << r.status().to_string();
    return r.ok() ? r.value().points : -1;
}

// X: day 0: S0 08:00-09:00, S1 12:00-13:00; day 1: S2 08:00-09:00, S3 10:00-11:00.
Schedule schedule_x() {
    return make_schedule({{0, 0, 480, 540}, {0, 1, 720, 780}, {1, 2, 480, 540}, {1, 3, 600, 660}});
}

// Y: day 0: S0, S1, S3 back to back from 08:00; day 1: S2.
Schedule schedule_y() {
    return make_schedule({{0, 0, 480, 540}, {0, 1, 540, 600}, {0, 3, 600, 660}, {1, 2, 480, 540}});
}

}  // namespace

// ---- Shooting days ----

TEST(SoftConstraintTest, ShootingDaysCountsDaysWithScenes) {
    const ProblemInstance p = make_instance();
    EXPECT_EQ(raw(SoftKind::ShootingDays, schedule_x(), p), 2);  // days 0 and 1
    EXPECT_EQ(raw(SoftKind::ShootingDays, schedule_y(), p), 2);
    EXPECT_EQ(raw(SoftKind::ShootingDays, make_schedule({}), p), 0);
    // Scenes on days 0 and 3 only: 2 days, the empty days between do not count.
    EXPECT_EQ(raw(SoftKind::ShootingDays, make_schedule({{0, 0, 480, 540}, {3, 1, 480, 540}}), p),
              2);
}

// ---- Location grouping ----

TEST(SoftConstraintTest, LocationGroupingCountsExtraDaysPerLocation) {
    const ProblemInstance p = make_instance();
    // X: LOC0 is used on days 0 and 1 -> 2 days -> 1 extra; LOC1 on day 1 only -> 0.
    EXPECT_EQ(raw(SoftKind::LocationGrouping, schedule_x(), p), 1);
    // Y: LOC0 only on day 0, LOC1 only on day 1 -> 0.
    EXPECT_EQ(raw(SoftKind::LocationGrouping, schedule_y(), p), 0);
    // S0 day 0, S1 day 2, S3 day 3, all LOC0 -> 3 days -> 2 extra.
    EXPECT_EQ(raw(SoftKind::LocationGrouping,
                  make_schedule({{0, 0, 480, 540}, {2, 1, 480, 540}, {3, 3, 480, 540}}), p),
              2);
}

// ---- Actor idle gaps ----

TEST(SoftConstraintTest, IdleGapIsHoursBetweenCallsRoundedUp) {
    const ProblemInstance p = make_instance();
    // X: A0 on day 0 waits 540 -> 720 = 180 min = 3 hours. A1 is alone each day.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, schedule_x(), p), 3);
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, schedule_y(), p), 0);
    // A0 waits 590 - 540 = 50 min -> 1 started hour.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, make_schedule({{0, 0, 480, 540}, {0, 1, 590, 650}}), p),
              1);
    // 601 - 540 = 61 min -> 2 started hours.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, make_schedule({{0, 0, 480, 540}, {0, 1, 601, 661}}), p),
              2);
}

TEST(SoftConstraintTest, IdleGapIgnoresOverlapsAndDaysBetweenWorkDays) {
    const ProblemInstance p = make_instance();
    // A0: S0 480-720, S1 500-560 (inside S0), S3 700-760 (starts before S0 ends) -> no gap.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps,
                  make_schedule({{0, 0, 480, 720}, {0, 1, 500, 560}, {0, 3, 700, 760}}), p),
              0);
    // A0 works on day 0 and day 3: days off in between are held/released and priced by cost(),
    // never scored here.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, make_schedule({{0, 0, 480, 540}, {3, 3, 480, 540}}), p),
              0);
}

TEST(SoftConstraintTest, IdleGapSortsByStartTimeNotByPosition) {
    const ProblemInstance p = make_instance();
    // Slots listed S1 (12:00) before S0 (08:00): the gap is still 540 -> 720 = 3 hours.
    EXPECT_EQ(raw(SoftKind::ActorIdleGaps, make_schedule({{0, 1, 720, 780}, {0, 0, 480, 540}}), p),
              3);
}

// ---- Descriptions ----

TEST(SoftConstraintTest, DescribeNamesTheViolation) {
    const ProblemInstance p = make_instance();
    const Schedule x = schedule_x();
    const std::string location = make_soft_constraint(SoftKind::LocationGrouping)->describe(x, p);
    EXPECT_NE(location.find("LOC0"), std::string::npos) << location;
    EXPECT_NE(location.find("2 different days"), std::string::npos) << location;
    const std::string idle = make_soft_constraint(SoftKind::ActorIdleGaps)->describe(x, p);
    EXPECT_NE(idle.find("A0"), std::string::npos) << idle;
    EXPECT_NE(idle.find("180 minute"), std::string::npos) << idle;
    EXPECT_NE(idle.find("shooting day 1"), std::string::npos) << idle;
    const std::string days = make_soft_constraint(SoftKind::ShootingDays)->describe(x, p);
    EXPECT_NE(days.find("2 shooting day"), std::string::npos) << days;

    const Schedule y = schedule_y();
    EXPECT_TRUE(make_soft_constraint(SoftKind::LocationGrouping)->describe(y, p).empty());
    EXPECT_TRUE(make_soft_constraint(SoftKind::ActorIdleGaps)->describe(y, p).empty());
}

// ---- Input checks and mapping ----

TEST(SoftConstraintTest, ScheduleOfAnotherShapeIsRejected) {
    const ProblemInstance p = make_instance();
    const Schedule wrong = Schedule::create(5, 4).value();
    for (int k = 0; k < kSoftKindCount; ++k) {
        const Result<PenaltyTotal> r =
            make_soft_constraint(static_cast<SoftKind>(k))->evaluate(wrong, p);
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.status().code(), StatusCode::InvalidArgument);
    }
}

TEST(SoftConstraintTest, KindNamesAndConstraintTypes) {
    EXPECT_EQ(soft_kind_name(SoftKind::ShootingDays), "SHOOTING_DAYS");
    EXPECT_EQ(soft_kind_name(SoftKind::LocationGrouping), "LOCATION_GROUPING");
    EXPECT_EQ(soft_kind_name(SoftKind::ActorIdleGaps), "ACTOR_IDLE_GAPS");
    EXPECT_FALSE(soft_kind_constraint_type(SoftKind::ShootingDays).has_value());
    EXPECT_EQ(soft_kind_constraint_type(SoftKind::LocationGrouping),
              ConstraintType::LocationGrouping);
    EXPECT_EQ(soft_kind_constraint_type(SoftKind::ActorIdleGaps), ConstraintType::ActorIdleTime);
    EXPECT_EQ(make_soft_constraint(static_cast<SoftKind>(99)), nullptr);
}

// ---- Rank to weight ----

TEST(RankWeightTest, LinearFormulaTimesStep) {
    // weight = (n - r + 1) * 100
    EXPECT_EQ(ranks_to_weights({1, 2, 3}).value(), (std::vector<std::int32_t>{300, 200, 100}));
    EXPECT_EQ(ranks_to_weights({3, 1, 2}).value(), (std::vector<std::int32_t>{100, 300, 200}));
    EXPECT_EQ(ranks_to_weights({1, 1, 3}).value(), (std::vector<std::int32_t>{300, 300, 100}));
    EXPECT_EQ(ranks_to_weights({1}).value(), (std::vector<std::int32_t>{100}));
    EXPECT_TRUE(ranks_to_weights({}).value().empty());
}

TEST(RankWeightTest, InvalidRanksAreRejected) {
    EXPECT_FALSE(ranks_to_weights({0, 1}).ok());
    EXPECT_FALSE(ranks_to_weights({1, 3}).ok());  // 3 > n = 2
    EXPECT_FALSE(ranks_to_weights({-1}).ok());
    EXPECT_EQ(ranks_to_weights({2}).status().code(), StatusCode::InvalidArgument);
}

TEST(RankWeightTest, WeightsFromRanksLeavesUnrankedKindsAtZero) {
    SoftRanks ranks;
    ranks.shooting_days = 1;
    ranks.actor_idle_gaps = 2;  // n = 2: ranks 1 -> 200, 2 -> 100
    const SoftWeights w = weights_from_ranks(ranks).value();
    EXPECT_EQ(w, (SoftWeights{200, 0, 100}));
    EXPECT_FALSE(weights_from_ranks(SoftRanks{}).ok());
    SoftRanks bad;
    bad.location_grouping = 2;  // n = 1, rank 2 is out of range
    EXPECT_FALSE(weights_from_ranks(bad).ok());
}

// ---- Profiles ----

TEST(SoftProfileTest, BuiltinProfilesAreDataAndValid) {
    const auto& profiles = builtin_profiles();
    const char* names[] = {"Budget Saver", "Time Saver", "Location Efficient", "Cast Efficient",
                           "Balanced"};
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        EXPECT_EQ(profiles[i].name, names[i]);
        EXPECT_TRUE(validate_profile(profiles[i]).ok()) << profiles[i].name;
    }
    ASSERT_NE(find_builtin_profile("Balanced"), nullptr);
    EXPECT_EQ(find_builtin_profile("Balanced")->weights, (SoftWeights{5, 5, 5}));
    EXPECT_EQ(find_builtin_profile("Time Saver")->weights, (SoftWeights{10, 2, 1}));
    EXPECT_EQ(find_builtin_profile("balanced"), nullptr);  // exact match only
}

TEST(SoftProfileTest, CustomProfileValidation) {
    EXPECT_TRUE(validate_profile({"Mine", {0, 0, 7}}).ok());
    EXPECT_FALSE(validate_profile({"", {1, 1, 1}}).ok());
    EXPECT_FALSE(validate_profile({"Zero", {0, 0, 0}}).ok());
    EXPECT_FALSE(validate_profile({"Neg", {-1, 1, 1}}).ok());
    EXPECT_FALSE(validate_profile({"Big", {kMaxWeight + 1, 1, 1}}).ok());
    EXPECT_TRUE(validate_profile({"Max", {kMaxWeight, 0, 0}}).ok());
    EXPECT_FALSE(validate_profile({std::string(65, 'a'), {1, 1, 1}}).ok());
}

// ---- Scoring ----

TEST(SoftScoreTest, WeightedTotalsAreHandCalculated) {
    const ProblemInstance p = make_instance();
    const Schedule x = schedule_x();  // raw: days 2, location 1, idle 3
    // Balanced 5/5/5: 2*5 + 1*5 + 3*5 = 30.
    const SoftScore balanced = score_soft(find_builtin_profile("Balanced")->weights, x, p).value();
    EXPECT_EQ(balanced.total.points, 30);
    ASSERT_EQ(balanced.lines.size(), 3u);
    EXPECT_EQ(balanced.lines[0].raw, 2);
    EXPECT_EQ(balanced.lines[1].raw, 1);
    EXPECT_EQ(balanced.lines[2].raw, 3);
    EXPECT_EQ(balanced.lines[2].weighted, 15);
    // Time Saver 10/2/1: 20 + 2 + 3 = 25.
    EXPECT_EQ(score_soft(find_builtin_profile("Time Saver")->weights, x, p).value().total.points,
              25);
    // Cast Efficient 2/1/10: 4 + 1 + 30 = 35.
    EXPECT_EQ(
        score_soft(find_builtin_profile("Cast Efficient")->weights, x, p).value().total.points, 35);
    // Y has raw 2/0/0: Balanced gives 10.
    EXPECT_EQ(
        score_soft(find_builtin_profile("Balanced")->weights, schedule_y(), p).value().total.points,
        10);
}

TEST(SoftScoreTest, ZeroWeightKindsAreSkipped) {
    const ProblemInstance p = make_instance();
    const SoftScore s = score_soft(SoftWeights{0, 0, 4}, schedule_x(), p).value();
    ASSERT_EQ(s.lines.size(), 1u);
    EXPECT_EQ(s.lines[0].kind, SoftKind::ActorIdleGaps);
    EXPECT_EQ(s.total.points, 12);  // 3 idle hours * 4
    EXPECT_EQ(score_soft(SoftWeights{}, schedule_x(), p).value().total.points, 0);
}

TEST(SoftScoreTest, InvalidWeightOrScheduleIsRejected) {
    const ProblemInstance p = make_instance();
    EXPECT_FALSE(score_soft(SoftWeights{-1, 0, 0}, schedule_x(), p).ok());
    EXPECT_FALSE(score_soft(SoftWeights{kMaxWeight + 1, 0, 0}, schedule_x(), p).ok());
    EXPECT_FALSE(score_soft(SoftWeights{1, 1, 1}, Schedule::create(5, 4).value(), p).ok());
}

TEST(SoftScoreTest, SameInputGivesSameOutput) {
    const ProblemInstance p = make_instance();
    const SoftWeights w{5, 5, 5};
    const SoftScore a = score_soft(w, schedule_x(), p).value();
    const SoftScore b = score_soft(w, schedule_x(), p).value();
    EXPECT_EQ(a.total, b.total);
    EXPECT_EQ(a.lines.size(), b.lines.size());
}

// ======================================================================================
// PreferredDates and ScheduleDisruption (the fourth and fifth soft kinds)
// ======================================================================================
//
// Same fixture (4 days, scenes S0..S3). Day ranges are half open: range(0, 2) is days 0 and 1.
//
// Preferences used below (PreferredDatesParams):
//   S0 prefers {0}        S1 prefers {0, 1} = range(0, 2)
//   S2 prefers {3}        S3 states nothing (no preference, never a point)
// Schedules (day: scenes), all slots one hour:
//   X  day 0: S0 S1       day 1: S2 S3          (the fixture's schedule X)
//   Y  day 0: S0 S1 S3    day 1: S2             (the fixture's schedule Y)
//   Z  day 2: S0 S1       day 3: S2 S3
namespace {

DayRange range(int from, int to) { return DayRange::create(dy(from), dy(to)).value(); }

PreferredDatesParams preferences() {
    PreferredDatesParams p;
    p.scenes.push_back({sc(0), {range(0, 1)}});
    p.scenes.push_back({sc(1), {range(0, 2)}});
    p.scenes.push_back({sc(2), {range(3, 4)}});
    return p;
}

Schedule schedule_z() {
    return make_schedule({{2, 0, 480, 540}, {2, 1, 540, 600}, {3, 2, 480, 540}, {3, 3, 540, 600}});
}

std::int64_t raw_with(SoftKind kind, const Schedule& s, const ProblemInstance& p,
                      const SoftContext& context) {
    const Result<PenaltyTotal> r = make_soft_constraint(kind)->evaluate(s, p, context);
    EXPECT_TRUE(r.ok()) << r.status().to_string();
    return r.ok() ? r.value().points : -1;
}

}  // namespace

// ---- PreferredDates ----

TEST(PreferredDatesTest, ACountsOnePointPerSceneOutsideItsPreferredDays) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    SoftContext context;
    context.preferred_dates = &prefs;
    // X: S0 on day 0 (preferred), S1 on day 0 (in 0..1), S2 on day 1 (prefers day 3: 1 point),
    // S3 states nothing (0). Total 1.
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, schedule_x(), p, context), 1);
    // Y: S0, S1 fine; S3 states nothing; S2 on day 1 again: 1.
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, schedule_y(), p, context), 1);
    // Z: S0 on day 2 (prefers 0: 1), S1 on day 2 (prefers 0..1: 1), S2 on day 3 (preferred: 0),
    // S3 states nothing (0). Total 2.
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, schedule_z(), p, context), 2);
}

TEST(PreferredDatesTest, BoundariesOfAHalfOpenRange) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    SoftContext context;
    context.preferred_dates = &prefs;
    // S1 prefers range(0, 2): day 1 is its last preferred day, day 2 is the first day outside.
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{1, 1, 480, 540}}), p, context), 0);
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{2, 1, 480, 540}}), p, context), 1);
}

TEST(PreferredDatesTest, SeveralRangesForOneScene) {
    const ProblemInstance p = make_instance();
    PreferredDatesParams prefs;
    prefs.scenes.push_back({sc(1), {range(0, 1), range(3, 4)}});  // days 0 and 3
    SoftContext context;
    context.preferred_dates = &prefs;
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{0, 1, 480, 540}}), p, context), 0);
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{2, 1, 480, 540}}), p, context), 1);
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{3, 1, 480, 540}}), p, context), 0);
}

TEST(PreferredDatesTest, UnplacedScenesAndSceneswithNoPreferenceCountZero) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    SoftContext context;
    context.preferred_dates = &prefs;
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({}), p, context), 0);
    // S3 states nothing; an entry with an empty day list states nothing either.
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, make_schedule({{3, 3, 480, 540}}), p, context), 0);
    PreferredDatesParams empty_entry;
    empty_entry.scenes.push_back({sc(0), {}});
    SoftContext other;
    other.preferred_dates = &empty_entry;
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, schedule_z(), p, other), 0);
}

TEST(PreferredDatesTest, NoPreferencesAtAllScoresZeroWithOrWithoutAContext) {
    const ProblemInstance p = make_instance();
    EXPECT_EQ(raw(SoftKind::PreferredDates, schedule_z(), p), 0);  // the two-argument evaluate
    EXPECT_EQ(raw_with(SoftKind::PreferredDates, schedule_z(), p, SoftContext{}), 0);
}

TEST(PreferredDatesTest, InvalidPreferencesAreRejected) {
    const ProblemInstance p = make_instance();
    PreferredDatesParams outside;
    outside.scenes.push_back({sc(4), {range(0, 1)}});  // the instance has scenes 0..3
    PreferredDatesParams duplicate;
    duplicate.scenes.push_back({sc(0), {range(0, 1)}});
    duplicate.scenes.push_back({sc(0), {range(1, 2)}});
    PreferredDatesParams negative;
    negative.scenes.push_back({sc(-1), {range(0, 1)}});
    for (const PreferredDatesParams* bad : {&outside, &duplicate, &negative}) {
        SoftContext context;
        context.preferred_dates = bad;
        const Result<PenaltyTotal> r =
            make_soft_constraint(SoftKind::PreferredDates)->evaluate(schedule_x(), p, context);
        ASSERT_FALSE(r.ok());
        EXPECT_EQ(r.status().code(), StatusCode::InvalidArgument);
    }
}

TEST(PreferredDatesTest, DescribeNamesTheSceneItsDayAndItsPreferredDays) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    SoftContext context;
    context.preferred_dates = &prefs;
    const std::string text =
        make_soft_constraint(SoftKind::PreferredDates)->describe(schedule_x(), p, context);
    // S2 is on day index 1 = "day 2"; it prefers day index 3 = "day 4".
    EXPECT_NE(text.find("Scene 'S2'"), std::string::npos) << text;
    EXPECT_NE(text.find("shooting day 2"), std::string::npos) << text;
    EXPECT_NE(text.find("day 4"), std::string::npos) << text;
    EXPECT_EQ(text.find("'S0'"), std::string::npos) << text;
    EXPECT_TRUE(make_soft_constraint(SoftKind::PreferredDates)
                    ->describe(make_schedule({{0, 0, 480, 540}}), p, context)
                    .empty());
}

// ---- ScheduleDisruption ----

TEST(ScheduleDisruptionTest, CountsOnePointPerSceneWhoseDayDiffers) {
    const ProblemInstance p = make_instance();
    const Schedule baseline = schedule_x();
    SoftContext context;
    context.baseline = &baseline;
    // Against X: Y has S0 day 0 = 0, S1 day 0 = 0 (its time changed, the day did not), S2 day 1 =
    // 1, and S3 moved from day 1 to day 0. One scene differs.
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, schedule_y(), p, context), 1);
    // Z moves S0 0->2, S1 0->2, S2 1->3 and S3 1->3: four.
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, schedule_z(), p, context), 4);
    // The baseline itself: nothing differs.
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, schedule_x(), p, context), 0);
}

TEST(ScheduleDisruptionTest, OnlyScenesPlacedInBothSchedulesCount) {
    const ProblemInstance p = make_instance();
    // Baseline without S3 and without S2: their moves cannot be counted.
    const Schedule baseline = make_schedule({{0, 0, 480, 540}, {0, 1, 720, 780}});
    SoftContext context;
    context.baseline = &baseline;
    // Z: S0 and S1 moved (2). S2 and S3 are not in the baseline (0 each).
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, schedule_z(), p, context), 2);
    // A scene placed in the baseline but not in the schedule is 0 too: only S0 is placed here, on
    // day 3 against day 0 (1); S1 is unplaced (0).
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, make_schedule({{3, 0, 480, 540}}), p, context),
              1);
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, make_schedule({}), p, context), 0);
}

TEST(ScheduleDisruptionTest, ASceneOnTheSameDayAtAnotherTimeOrPositionIsNotDisruption) {
    const ProblemInstance p = make_instance();
    const Schedule baseline = make_schedule({{0, 0, 480, 540}, {0, 1, 540, 600}});
    SoftContext context;
    context.baseline = &baseline;
    // Same day, order swapped and times changed.
    const Schedule moved = make_schedule({{0, 1, 600, 660}, {0, 0, 700, 760}});
    EXPECT_EQ(raw_with(SoftKind::ScheduleDisruption, moved, p, context), 0);
}

TEST(ScheduleDisruptionTest, ABaselineIsRequiredAndMustFitTheInstance) {
    const ProblemInstance p = make_instance();
    const std::unique_ptr<SoftConstraint> owner =
        make_soft_constraint(SoftKind::ScheduleDisruption);
    const SoftConstraint& kind = *owner;
    // No baseline: not 0 (that would hide the missing input).
    const Result<PenaltyTotal> none = kind.evaluate(schedule_x(), p);
    ASSERT_FALSE(none.ok());
    EXPECT_EQ(none.status().code(), StatusCode::InvalidArgument);
    EXPECT_FALSE(kind.evaluate(schedule_x(), p, SoftContext{}).ok());
    // A baseline with other counts.
    const Schedule wrong = Schedule::create(5, 4).value();
    SoftContext context;
    context.baseline = &wrong;
    const Result<PenaltyTotal> shape = kind.evaluate(schedule_x(), p, context);
    ASSERT_FALSE(shape.ok());
    EXPECT_EQ(shape.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(kind.describe(schedule_x(), p, context).find("cannot evaluate"), std::string::npos);
}

TEST(ScheduleDisruptionTest, DescribeNamesTheSceneAndBothDays) {
    const ProblemInstance p = make_instance();
    const Schedule baseline = schedule_x();
    SoftContext context;
    context.baseline = &baseline;
    const std::string text =
        make_soft_constraint(SoftKind::ScheduleDisruption)->describe(schedule_y(), p, context);
    // S3: baseline day index 1 = "day 2", now day index 0 = "day 1".
    EXPECT_NE(text.find("Scene 'S3'"), std::string::npos) << text;
    EXPECT_NE(text.find("shooting day 2"), std::string::npos) << text;
    EXPECT_NE(text.find("shooting day 1"), std::string::npos) << text;
    EXPECT_EQ(text.find("'S1'"), std::string::npos) << text;
}

// ---- Kinds, names, weights, ranks, profiles ----

TEST(NewSoftKindsTest, NamesTypesAndCount) {
    EXPECT_EQ(kSoftKindCount, 5);
    EXPECT_EQ(soft_kind_name(SoftKind::PreferredDates), "PREFERRED_DATES");
    EXPECT_EQ(soft_kind_name(SoftKind::ScheduleDisruption), "SCHEDULE_DISRUPTION");
    EXPECT_EQ(soft_kind_constraint_type(SoftKind::PreferredDates), ConstraintType::PreferredDates);
    EXPECT_EQ(soft_kind_constraint_type(SoftKind::ScheduleDisruption),
              ConstraintType::ScheduleDisruption);
    EXPECT_EQ(make_soft_constraint(SoftKind::PreferredDates)->kind(), SoftKind::PreferredDates);
    EXPECT_EQ(make_soft_constraint(SoftKind::ScheduleDisruption)->kind(),
              SoftKind::ScheduleDisruption);
}

TEST(NewSoftKindsTest, WeightOfAndEqualityCoverTheNewKinds) {
    const SoftWeights w{1, 2, 3, 4, 5};
    EXPECT_EQ(w.weight_of(SoftKind::PreferredDates), 4);
    EXPECT_EQ(w.weight_of(SoftKind::ScheduleDisruption), 5);
    EXPECT_FALSE(w == (SoftWeights{1, 2, 3, 4, 6}));
    EXPECT_FALSE(w == (SoftWeights{1, 2, 3, 0, 5}));
}

TEST(NewSoftKindsTest, TheBuiltInProfilesWeighTheNewKindsZero) {
    // The first three weights are the documented ones; the new two are 0, so no existing score
    // changes.
    const std::vector<SoftWeights> expected = {
        {6, 3, 6, 0, 0}, {10, 2, 1, 0, 0}, {2, 10, 1, 0, 0}, {2, 1, 10, 0, 0}, {5, 5, 5, 0, 0}};
    const auto& profiles = builtin_profiles();
    ASSERT_EQ(profiles.size(), expected.size());
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        EXPECT_EQ(profiles[i].weights, expected[i]) << profiles[i].name;
        EXPECT_TRUE(validate_profile(profiles[i]).ok());
    }
}

TEST(NewSoftKindsTest, BuiltInProfilesScoreTheSameWithoutAContext) {
    const ProblemInstance p = make_instance();
    // X has raw 2 / 1 / 3 (days / grouping / idle): the totals worked out per profile.
    //   Budget Saver 6/3/6          2*6 + 1*3 + 3*6 = 12 + 3 + 18 = 33
    //   Time Saver 10/2/1           2*10 + 1*2 + 3*1 = 20 + 2 + 3 = 25
    //   Location Efficient 2/10/1   2*2 + 1*10 + 3*1 = 4 + 10 + 3 = 17
    //   Cast Efficient 2/1/10       2*2 + 1*1 + 3*10 = 4 + 1 + 30 = 35
    //   Balanced 5/5/5              2*5 + 1*5 + 3*5 = 30
    const std::vector<std::int64_t> totals = {33, 25, 17, 35, 30};
    const auto& profiles = builtin_profiles();
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        const Result<SoftScore> s = score_soft(profiles[i].weights, schedule_x(), p);
        ASSERT_TRUE(s.ok()) << profiles[i].name << ": " << s.status().to_string();
        EXPECT_EQ(s.value().total.points, totals[i]) << profiles[i].name;
        EXPECT_EQ(s.value().lines.size(), 3U) << profiles[i].name;
    }
}

TEST(NewSoftKindsTest, ProfileValidationCoversTheNewWeights) {
    EXPECT_TRUE(validate_profile({"Only preferred", {0, 0, 0, 7, 0}}).ok());
    EXPECT_TRUE(validate_profile({"Only disruption", {0, 0, 0, 0, kMaxWeight}}).ok());
    EXPECT_FALSE(validate_profile({"Bad", {1, 0, 0, -1, 0}}).ok());
    EXPECT_FALSE(validate_profile({"Bad", {1, 0, 0, 0, kMaxWeight + 1}}).ok());
}

TEST(NewSoftKindsTest, RanksIncludeTheNewKinds) {
    SoftRanks ranks;
    ranks.shooting_days = 1;
    ranks.preferred_dates = 2;
    ranks.schedule_disruption = 3;
    // n = 3: rank 1 -> 300, rank 2 -> 200, rank 3 -> 100; the unranked kinds stay 0.
    const Result<SoftWeights> w = weights_from_ranks(ranks);
    ASSERT_TRUE(w.ok()) << w.status().to_string();
    EXPECT_EQ(w.value(), (SoftWeights{300, 0, 0, 200, 100}));
    SoftRanks only_new;
    only_new.schedule_disruption = 1;
    EXPECT_EQ(weights_from_ranks(only_new).value(), (SoftWeights{0, 0, 0, 0, 100}));
}

// ---- Scoring ----

TEST(NewSoftScoreTest, WeightedTotalsAreHandCalculated) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    const Schedule baseline = schedule_x();
    SoftContext context;
    context.preferred_dates = &prefs;
    context.baseline = &baseline;
    // Z against the preferences: 2. Z against the baseline X: 4. Z itself: 2 shooting days (days
    // 2 and 3), S0 S1 S3 at LOC0 on days 2 and 3 = 1 extra day, S0 and S1 are back to back (0 idle
    // for A0 on day 2), S3 alone on day 3: idle 0.
    const SoftWeights weights{0, 0, 0, 3, 5};
    const Result<SoftScore> s = score_soft(weights, schedule_z(), p, context);
    ASSERT_TRUE(s.ok()) << s.status().to_string();
    ASSERT_EQ(s.value().lines.size(), 2U);
    EXPECT_EQ(s.value().lines[0].kind, SoftKind::PreferredDates);
    EXPECT_EQ(s.value().lines[0].raw, 2);
    EXPECT_EQ(s.value().lines[0].weighted, 6);  // 2 * 3
    EXPECT_EQ(s.value().lines[1].kind, SoftKind::ScheduleDisruption);
    EXPECT_EQ(s.value().lines[1].raw, 4);
    EXPECT_EQ(s.value().lines[1].weighted, 20);  // 4 * 5
    EXPECT_EQ(s.value().total.points, 26);
}

TEST(NewSoftScoreTest, AllFiveKindsTogetherInSoftKindOrder) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    const Schedule baseline = schedule_x();
    SoftContext context;
    context.preferred_dates = &prefs;
    context.baseline = &baseline;
    // Y against X's baseline and the preferences: days 2 / grouping 0 / idle 0 / preferred 1 /
    // disruption 1. With weights 1, 2, 3, 4, 5: 2 + 0 + 0 + 4 + 5 = 11.
    const Result<SoftScore> s = score_soft(SoftWeights{1, 2, 3, 4, 5}, schedule_y(), p, context);
    ASSERT_TRUE(s.ok()) << s.status().to_string();
    ASSERT_EQ(s.value().lines.size(), 5U);
    const std::vector<std::int64_t> weighted = {2, 0, 0, 4, 5};
    for (std::size_t i = 0; i < weighted.size(); ++i) {
        EXPECT_EQ(static_cast<int>(s.value().lines[i].kind), static_cast<int>(i));
        EXPECT_EQ(s.value().lines[i].weighted, weighted[i]) << i;
    }
    EXPECT_EQ(s.value().total.points, 11);
}

TEST(NewSoftScoreTest, TheThreeArgumentScoreIsTheEmptyContextScore) {
    const ProblemInstance p = make_instance();
    const SoftWeights weights{5, 5, 5, 7, 0};
    EXPECT_EQ(score_soft(weights, schedule_x(), p).value().total.points,
              score_soft(weights, schedule_x(), p, SoftContext{}).value().total.points);
    // Preferred dates with no preferences stated: 0 points, but the line is still there.
    const Result<SoftScore> s = score_soft(weights, schedule_x(), p);
    ASSERT_TRUE(s.ok());
    ASSERT_EQ(s.value().lines.size(), 4U);
    EXPECT_EQ(s.value().lines[3].raw, 0);
}

TEST(NewSoftScoreTest, ADisruptionWeightWithNoBaselineIsAnError) {
    const ProblemInstance p = make_instance();
    const Result<SoftScore> s = score_soft(SoftWeights{0, 0, 0, 0, 1}, schedule_x(), p);
    ASSERT_FALSE(s.ok());
    EXPECT_EQ(s.status().code(), StatusCode::InvalidArgument);
    // Weight 0 asks for nothing, so the missing baseline is not looked at.
    EXPECT_TRUE(score_soft(SoftWeights{1, 0, 0, 0, 0}, schedule_x(), p).ok());
}

TEST(NewSoftScoreTest, WeightsOfTheNewKindsAreRangeChecked) {
    const ProblemInstance p = make_instance();
    EXPECT_FALSE(score_soft(SoftWeights{0, 0, 0, -1, 0}, schedule_x(), p).ok());
    EXPECT_FALSE(score_soft(SoftWeights{0, 0, 0, kMaxWeight + 1, 0}, schedule_x(), p).ok());
    const PreferredDatesParams prefs = preferences();
    SoftContext context;
    context.preferred_dates = &prefs;
    // The largest weight is fine: raw 1 (schedule X) * 1,000,000.
    const Result<SoftScore> s =
        score_soft(SoftWeights{0, 0, 0, kMaxWeight, 0}, schedule_x(), p, context);
    ASSERT_TRUE(s.ok()) << s.status().to_string();
    EXPECT_EQ(s.value().total.points, kMaxWeight);
}

TEST(NewSoftScoreTest, SameInputGivesSameOutput) {
    const ProblemInstance p = make_instance();
    const PreferredDatesParams prefs = preferences();
    const Schedule baseline = schedule_x();
    SoftContext context;
    context.preferred_dates = &prefs;
    context.baseline = &baseline;
    const SoftWeights weights{1, 2, 3, 4, 5};
    const SoftScore a = score_soft(weights, schedule_z(), p, context).value();
    const SoftScore b = score_soft(weights, schedule_z(), p, context).value();
    EXPECT_EQ(a.total.points, b.total.points);
    ASSERT_EQ(a.lines.size(), b.lines.size());
    for (std::size_t i = 0; i < a.lines.size(); ++i) {
        EXPECT_EQ(a.lines[i].raw, b.lines[i].raw);
        EXPECT_EQ(a.lines[i].weighted, b.lines[i].weighted);
    }
}
