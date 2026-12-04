#include "cuecut/engine/lock_compiler.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/lock.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/schedule.hpp"

using namespace cuecut::engine;

namespace {

// Four days (0..3). Every expected value below is worked out from these facts.
//   locations L1, L2 (index 0, 1): available every day.
//   actors A1 (0): available days 0-3. A2 (1): available days 0, 1, 2 (not 3). A3 (2): in no scene.
//   scene S0 (0): L1, A1.        domain: days 0, 1, 2, 3 (A1 is free every day)
//   scene S1 (1): L1, A1 + A2.   domain: days 0, 1, 2     (A2 is not available on day 3)
//   scene S2 (2): L2, A2.        domain: days 0, 1, 2
//   scene S3 (3): L2, A1.        domain: days 0, 1, 2, 3
//   scene S4 (4): L1, no actor.  domain: days 0, 1, 2, 3
constexpr SceneIdx kS0{0};
constexpr SceneIdx kS1{1};
constexpr SceneIdx kS2{2};
constexpr SceneIdx kS3{3};
constexpr SceneIdx kS4{4};
constexpr LocationIdx kL1{0};
constexpr LocationIdx kL2{1};
constexpr ActorIdx kA1{0};
constexpr ActorIdx kA2{1};
constexpr ActorIdx kA3{2};

std::string scene_json(const std::string& id, const std::string& location,
                       const std::string& actors) {
    return "{ \"id\": \"" + id + "\", \"location_id\": \"" + location + "\", \"actor_ids\": [" +
           actors +
           "], \"page_eighths\": 8, \"interior_exterior\": \"INTERIOR\", \"day_night\": \"DAY\", "
           "\"duration_minutes\": 60, \"priority\": 1 }";
}

ProblemInstance problem() {
    const std::string json =
        "{ \"day_count\": 4, \"production_calendar\": { \"day_zero_weekday\": \"MONDAY\" },"
        "  \"locations\": ["
        "    { \"id\": \"L1\", \"availability\": [ { \"start_day\": 0, \"end_day\": 4 } ] },"
        "    { \"id\": \"L2\", \"availability\": [ { \"start_day\": 0, \"end_day\": 4 } ] } ],"
        "  \"actors\": ["
        "    { \"id\": \"A1\", \"availability\": [ { \"start_day\": 0, \"end_day\": 4 } ] },"
        "    { \"id\": \"A2\", \"availability\": [ { \"start_day\": 0, \"end_day\": 3 } ] },"
        "    { \"id\": \"A3\", \"availability\": [ { \"start_day\": 0, \"end_day\": 4 } ] } ],"
        "  \"scenes\": [" +
        scene_json("S0", "L1", "\"A1\"") + "," + scene_json("S1", "L1", "\"A1\", \"A2\"") + "," +
        scene_json("S2", "L2", "\"A2\"") + "," + scene_json("S3", "L2", "\"A1\"") + "," +
        scene_json("S4", "L1", "") + "] }";
    Result<ProblemInstance> loaded = load_instance_json(json);
    EXPECT_TRUE(loaded.ok()) << loaded.status().to_string();
    return std::move(loaded).value();
}

Interval window(int start, int end) { return Interval::create(Minute{start}, Minute{end}).value(); }

LockSpec lock(LockKind kind, LockTarget target, LockValue value, const std::string& tag) {
    Result<LockSpec> made = LockSpec::create(LockSpec::Spec{kind, std::move(target), std::move(value), tag});
    EXPECT_TRUE(made.ok()) << made.status().to_string();
    return std::move(made).value();
}

LockSpec scene_lock(SceneIdx scene, int day, const std::string& tag) {
    return lock(LockKind::Scene, scene, DayIdx{day}, tag);
}
LockSpec day_lock(int day, std::vector<SceneIdx> scenes, const std::string& tag) {
    return lock(LockKind::Day, DayIdx{day}, std::move(scenes), tag);
}
LockSpec location_lock(int day, LocationIdx location, const std::string& tag) {
    return lock(LockKind::Location, DayIdx{day}, location, tag);
}
LockSpec actor_lock(ActorIdx actor, int day, const std::string& tag) {
    return lock(LockKind::Actor, actor, DayIdx{day}, tag);
}
LockSpec time_lock(SceneIdx scene, Interval w, const std::string& tag) {
    return lock(LockKind::Time, scene, w, tag);
}
LockSpec sequence_lock(SceneIdx scene, int position, const std::string& tag) {
    return lock(LockKind::Sequence, scene, static_cast<std::int32_t>(position), tag);
}
LockSpec schedule_lock(int frozen_days, const std::string& tag) {
    return lock(LockKind::Schedule, std::string("baseline"), DayIdx{frozen_days}, tag);
}

Result<CompiledLocks> compile(const ProblemInstance& p, const std::vector<LockSpec>& locks,
                              const Schedule* baseline = nullptr) {
    return compile_locks(p, locks, baseline);
}

// The baseline: day 0 [S0 480-540, S3 540-600], day 1 [S2 480-540], day 2 [S1 480-540], day 3 empty.
Schedule baseline(const ProblemInstance& p) {
    Schedule s = Schedule::create(p.day_count(), p.scene_count()).value();
    const auto add = [&](int day, int pos, SceneIdx scene, int start, int end) {
        EXPECT_TRUE(s.add_scene(DayIdx{day}, pos, Slot{scene, start, end, false}).ok());
    };
    add(0, 0, kS0, 480, 540);
    add(0, 1, kS3, 540, 600);
    add(1, 0, kS2, 480, 540);
    add(2, 0, kS1, 480, 540);
    return s;
}

// A contradiction: Infeasible, and both locks are named by tag.
void expect_clash(const Result<CompiledLocks>& r, const std::string& first,
                  const std::string& second) {
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::Infeasible) << r.status().to_string();
    const std::string text = r.status().to_string();
    EXPECT_NE(text.find("'" + first + "'"), std::string::npos) << text;
    EXPECT_NE(text.find("'" + second + "'"), std::string::npos) << text;
}

}  // namespace

// ---- One compile test per lock kind -----------------------------------------------------------

TEST(LockCompiler, NoLocksCompileToNothing) {
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    EXPECT_TRUE(r.value().empty());
    EXPECT_TRUE(r.value().locked_scenes.empty());
}

TEST(LockCompiler, SceneLockFixesTheSceneToItsDay) {
    // Scene lock S1 -> day 2 (S1's domain is days 0-2, so day 2 is its last feasible day).
    // fixed = [S1 on day 2]; S1 is the only locked scene; no window, no position, no extra rule.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {scene_lock(kS1, 2, "sc")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    const CompiledLocks& c = r.value();
    ASSERT_EQ(c.fixed.size(), 1U);
    EXPECT_EQ(c.fixed[0].scene, kS1);
    EXPECT_EQ(c.fixed[0].day, DayIdx{2});
    EXPECT_EQ(c.fixed[0].day_tag, "sc");
    EXPECT_FALSE(c.fixed[0].window.has_value());
    EXPECT_FALSE(c.fixed[0].position.has_value());
    EXPECT_EQ(c.locked_scenes, (std::vector<SceneIdx>{kS1}));
    EXPECT_TRUE(c.is_locked(kS1));
    EXPECT_FALSE(c.is_locked(kS0));
    EXPECT_TRUE(c.open.empty());
    EXPECT_TRUE(c.extra.empty());
}

TEST(LockCompiler, DayLockFixesItsScenesAndClosesTheDayToOthers) {
    // Day lock: day 1 holds {S3, S0}. Both scenes are fixed to day 1, listed by scene index
    // (S0, S3) whatever the order given; the day accepts no other scene: one DayOnly rule whose
    // scenes are sorted [S0, S3].
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {day_lock(1, {kS3, kS0}, "d1")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    const CompiledLocks& c = r.value();
    ASSERT_EQ(c.fixed.size(), 2U);
    EXPECT_EQ(c.fixed[0].scene, kS0);
    EXPECT_EQ(c.fixed[1].scene, kS3);
    EXPECT_EQ(c.fixed[0].day, DayIdx{1});
    EXPECT_EQ(c.fixed[1].day, DayIdx{1});
    EXPECT_EQ(c.locked_scenes, (std::vector<SceneIdx>{kS0, kS3}));
    ASSERT_EQ(c.extra.size(), 1U);
    EXPECT_EQ(c.extra[0].kind, ExtraKind::DayOnly);
    EXPECT_EQ(c.extra[0].day, DayIdx{1});
    EXPECT_EQ(c.extra[0].scenes, (std::vector<SceneIdx>{kS0, kS3}));
    EXPECT_EQ(c.extra[0].tag, "d1");
}

TEST(LockCompiler, EmptyDayLockMeansNoShootingThatDay) {
    // Day lock: day 2 holds nothing. No scene is fixed; DayOnly(day 2, no scenes).
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {day_lock(2, {}, "off")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    EXPECT_TRUE(r.value().fixed.empty());
    ASSERT_EQ(r.value().extra.size(), 1U);
    EXPECT_EQ(r.value().extra[0].kind, ExtraKind::DayOnly);
    EXPECT_TRUE(r.value().extra[0].scenes.empty());
}

TEST(LockCompiler, LocationLockBecomesADayLocationRule) {
    // Location lock: day 1 at L2. No scene is fixed (a scene may or may not be shot that day);
    // one DayLocation rule (day 1, L2).
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {location_lock(1, kL2, "loc")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    EXPECT_TRUE(r.value().fixed.empty());
    ASSERT_EQ(r.value().extra.size(), 1U);
    EXPECT_EQ(r.value().extra[0].kind, ExtraKind::DayLocation);
    EXPECT_EQ(r.value().extra[0].day, DayIdx{1});
    EXPECT_EQ(r.value().extra[0].location, kL2);
    EXPECT_EQ(r.value().extra[0].tag, "loc");
}

TEST(LockCompiler, ActorLockBecomesAnActorWorksRule) {
    // Actor lock: A1 works on day 0. A1's scenes S0, S1, S3 all have day 0 in their domain, so
    // the lock can be met; one ActorWorks rule (A1, day 0).
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {actor_lock(kA1, 0, "act")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    EXPECT_TRUE(r.value().fixed.empty());
    ASSERT_EQ(r.value().extra.size(), 1U);
    EXPECT_EQ(r.value().extra[0].kind, ExtraKind::ActorWorks);
    EXPECT_EQ(r.value().extra[0].actor, kA1);
    EXPECT_EQ(r.value().extra[0].day, DayIdx{0});
}

TEST(LockCompiler, TimeLockOnAFreeSceneStaysOpenAndOnAFixedSceneJoinsItsPin) {
    const ProblemInstance p = problem();
    // Alone: S2 keeps its day open; the window [480, 720) is an open pin; nothing is locked.
    {
        const Result<CompiledLocks> r = compile(p, {time_lock(kS2, window(480, 720), "t")});
        ASSERT_TRUE(r.ok()) << r.status().to_string();
        EXPECT_TRUE(r.value().fixed.empty());
        EXPECT_TRUE(r.value().locked_scenes.empty());
        ASSERT_EQ(r.value().open.size(), 1U);
        EXPECT_EQ(r.value().open[0].scene, kS2);
        EXPECT_FALSE(r.value().open[0].day.has_value());
        EXPECT_EQ(r.value().open[0].window, window(480, 720));
        EXPECT_EQ(r.value().open[0].window_tag, "t");
    }
    // With a Scene lock the same window is part of the fixed pin: S2 on day 1, [480, 720).
    {
        const Result<CompiledLocks> r =
            compile(p, {scene_lock(kS2, 1, "sc"), time_lock(kS2, window(480, 720), "t")});
        ASSERT_TRUE(r.ok()) << r.status().to_string();
        EXPECT_TRUE(r.value().open.empty());
        ASSERT_EQ(r.value().fixed.size(), 1U);
        EXPECT_EQ(r.value().fixed[0].day, DayIdx{1});
        EXPECT_EQ(r.value().fixed[0].window, window(480, 720));
        EXPECT_EQ(r.value().fixed[0].day_tag, "sc");
        EXPECT_EQ(r.value().fixed[0].window_tag, "t");
    }
}

TEST(LockCompiler, TwoOverlappingTimeLocksCompileToTheirIntersection) {
    // [480, 720) and [600, 900) share [600, 720): the scene's window is [600, 720).
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r =
        compile(p, {time_lock(kS2, window(480, 720), "a"), time_lock(kS2, window(600, 900), "b")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    ASSERT_EQ(r.value().open.size(), 1U);
    EXPECT_EQ(r.value().open[0].window, window(600, 720));
}

TEST(LockCompiler, SequenceLockOnAFreeSceneStaysOpenAndOnAFixedSceneJoinsItsPin) {
    const ProblemInstance p = problem();
    {
        const Result<CompiledLocks> r = compile(p, {sequence_lock(kS0, 1, "q")});
        ASSERT_TRUE(r.ok()) << r.status().to_string();
        EXPECT_TRUE(r.value().fixed.empty());
        ASSERT_EQ(r.value().open.size(), 1U);
        EXPECT_EQ(r.value().open[0].position, 1);
        EXPECT_EQ(r.value().open[0].position_tag, "q");
    }
    {
        const Result<CompiledLocks> r =
            compile(p, {scene_lock(kS0, 3, "sc"), sequence_lock(kS0, 0, "q")});
        ASSERT_TRUE(r.ok()) << r.status().to_string();
        ASSERT_EQ(r.value().fixed.size(), 1U);
        EXPECT_EQ(r.value().fixed[0].day, DayIdx{3});
        EXPECT_EQ(r.value().fixed[0].position, 0);
        EXPECT_EQ(r.value().locked_scenes, (std::vector<SceneIdx>{kS0}));
    }
}

TEST(LockCompiler, ScheduleLockFreezesTheBaselineDaysBeforeTheGivenDay) {
    // Baseline: day 0 [S0 480-540, S3 540-600], day 1 [S2 480-540], day 2 [S1 480-540].
    // Schedule lock with value 2 freezes days [0, 2): day 0 and day 1; day 2 stays free.
    //   fixed (by scene): S0 day 0 [480,540) pos 0; S2 day 1 [480,540) pos 0; S3 day 0 [540,600) pos 1.
    //   extra: DayOnly(day 0, {S0, S3}), DayOnly(day 1, {S2}). S1 (day 2) is not touched.
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    const Result<CompiledLocks> r = compile(p, {schedule_lock(2, "freeze")}, &base);
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    const CompiledLocks& c = r.value();
    ASSERT_EQ(c.fixed.size(), 3U);
    EXPECT_EQ(c.fixed[0].scene, kS0);
    EXPECT_EQ(c.fixed[0].day, DayIdx{0});
    EXPECT_EQ(c.fixed[0].window, window(480, 540));
    EXPECT_EQ(c.fixed[0].position, 0);
    EXPECT_EQ(c.fixed[1].scene, kS2);
    EXPECT_EQ(c.fixed[1].day, DayIdx{1});
    EXPECT_EQ(c.fixed[1].window, window(480, 540));
    EXPECT_EQ(c.fixed[1].position, 0);
    EXPECT_EQ(c.fixed[2].scene, kS3);
    EXPECT_EQ(c.fixed[2].day, DayIdx{0});
    EXPECT_EQ(c.fixed[2].window, window(540, 600));
    EXPECT_EQ(c.fixed[2].position, 1);
    EXPECT_EQ(c.locked_scenes, (std::vector<SceneIdx>{kS0, kS2, kS3}));
    ASSERT_EQ(c.extra.size(), 2U);
    EXPECT_EQ(c.extra[0].kind, ExtraKind::DayOnly);
    EXPECT_EQ(c.extra[0].day, DayIdx{0});
    EXPECT_EQ(c.extra[0].scenes, (std::vector<SceneIdx>{kS0, kS3}));
    EXPECT_EQ(c.extra[1].day, DayIdx{1});
    EXPECT_EQ(c.extra[1].scenes, (std::vector<SceneIdx>{kS2}));
    EXPECT_EQ(c.extra[1].tag, "freeze");
}

TEST(LockCompiler, ScheduleLockOfAnEmptyBaselineDayClosesThatDay) {
    // Freezing days [0, 4) of the baseline also freezes day 3, which has no scene: DayOnly(day 3, {}).
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    const Result<CompiledLocks> r = compile(p, {schedule_lock(4, "freeze")}, &base);
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    ASSERT_EQ(r.value().extra.size(), 4U);
    EXPECT_EQ(r.value().extra[3].day, DayIdx{3});
    EXPECT_TRUE(r.value().extra[3].scenes.empty());
    EXPECT_EQ(r.value().locked_scenes.size(), 4U);  // S0, S1, S2, S3 are in the baseline
}

TEST(LockCompiler, CompilingTwiceGivesTheSameAnswer) {
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    const std::vector<LockSpec> locks{day_lock(1, {kS4}, "d"), scene_lock(kS1, 2, "s"),
                                      schedule_lock(1, "f"), actor_lock(kA2, 2, "a")};
    const Result<CompiledLocks> a = compile(p, locks, &base);
    const Result<CompiledLocks> b = compile(p, locks, &base);
    ASSERT_TRUE(a.ok()) << a.status().to_string();
    ASSERT_TRUE(b.ok());
    EXPECT_EQ(a.value().locked_scenes, b.value().locked_scenes);
    ASSERT_EQ(a.value().extra.size(), b.value().extra.size());
    for (std::size_t i = 0; i < a.value().extra.size(); ++i) {
        EXPECT_EQ(a.value().extra[i].tag, b.value().extra[i].tag);
        EXPECT_EQ(a.value().extra[i].scenes, b.value().extra[i].scenes);
    }
}

// ---- Locks that agree are not contradictions --------------------------------------------------

TEST(LockCompiler, LocksThatAgreeCompileWithoutError) {
    // Scene lock S0 -> day 1, a Day lock for day 1 that lists S0, a Location lock for day 1 at
    // L1 (S0's location) and an Actor lock A1 on day 1 (S0 has A1). Everything holds together:
    // S0 is fixed to day 1 once, the first lock to say so ("sc") keeps its tag.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r =
        compile(p, {scene_lock(kS0, 1, "sc"), day_lock(1, {kS0}, "d"),
                    location_lock(1, kL1, "loc"), actor_lock(kA1, 1, "act")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    ASSERT_EQ(r.value().fixed.size(), 1U);
    EXPECT_EQ(r.value().fixed[0].day_tag, "sc");
    EXPECT_EQ(r.value().extra.size(), 3U);
}

// ---- Contradictions: an error naming both locks, never a silent choice ------------------------

TEST(LockCompilerContradiction, TwoDaysForOneScene) {
    const ProblemInstance p = problem();
    expect_clash(compile(p, {scene_lock(kS1, 0, "first"), scene_lock(kS1, 1, "second")}), "first",
                 "second");
}

TEST(LockCompilerContradiction, SceneLockAndDayLockListingItOnAnotherDay) {
    const ProblemInstance p = problem();
    expect_clash(compile(p, {scene_lock(kS1, 1, "sc"), day_lock(0, {kS1}, "dl")}), "sc", "dl");
}

TEST(LockCompilerContradiction, DayLockExcludesASceneLockedToThatDay) {
    // The Day lock for day 1 lists only S0; Scene lock puts S1 on day 1. Either order.
    const ProblemInstance p = problem();
    expect_clash(compile(p, {scene_lock(kS1, 1, "sc"), day_lock(1, {kS0}, "dl")}), "sc", "dl");
    expect_clash(compile(p, {day_lock(1, {kS0}, "dl"), scene_lock(kS1, 1, "sc")}), "sc", "dl");
}

TEST(LockCompilerContradiction, DayLockExcludesAScenePinnedByTheBaseline) {
    // Baseline day 0 holds S0 and S3. Freezing day 0 and a Day lock for day 0 that lists only S0
    // disagree about S3.
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    expect_clash(compile(p, {schedule_lock(1, "frz"), day_lock(0, {kS0}, "dl")}, &base), "frz",
                 "dl");
}

TEST(LockCompilerContradiction, TwoDayLocksForOneDayWithDifferentScenes) {
    const ProblemInstance p = problem();
    expect_clash(compile(p, {day_lock(1, {kS0}, "a"), day_lock(1, {kS0, kS3}, "b")}), "a", "b");
}

TEST(LockCompilerContradiction, SameDayLocksWithTheSameScenesAreNotAContradiction) {
    const ProblemInstance p = problem();
    EXPECT_TRUE(compile(p, {day_lock(1, {kS0, kS3}, "a"), day_lock(1, {kS3, kS0}, "b")}).ok());
}

TEST(LockCompilerContradiction, LockOnADayOutsideTheScenesDomain) {
    // S1 has A2, who is not available on day 3: day 3 is not in S1's domain. One lock is at
    // fault, so the error names that lock, and the scene.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {scene_lock(kS1, 3, "far")});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::Infeasible) << r.status().to_string();
    EXPECT_NE(r.status().to_string().find("'far'"), std::string::npos);
    EXPECT_NE(r.status().to_string().find("S1"), std::string::npos);
    // The same through a Day lock that lists S1 on day 3.
    const Result<CompiledLocks> via_day = compile(p, {day_lock(3, {kS1}, "dl")});
    ASSERT_FALSE(via_day.ok());
    EXPECT_EQ(via_day.status().code(), StatusCode::Infeasible);
    EXPECT_NE(via_day.status().to_string().find("'dl'"), std::string::npos);
    // Day 2, the last day of the domain, is fine (boundary).
    EXPECT_TRUE(compile(p, {scene_lock(kS1, 2, "ok")}).ok());
}

TEST(LockCompilerContradiction, LocationLockAgainstASceneFixedToThatDay) {
    // Day 1 is locked to L2; S0 (at L1) is fixed to day 1.
    const ProblemInstance p = problem();
    expect_clash(compile(p, {location_lock(1, kL2, "loc"), scene_lock(kS0, 1, "sc")}), "loc", "sc");
    expect_clash(compile(p, {scene_lock(kS0, 1, "sc"), location_lock(1, kL2, "loc")}), "loc", "sc");
}

TEST(LockCompilerContradiction, TwoLocationLocksForOneDay) {
    const ProblemInstance p = problem();
    expect_clash(compile(p, {location_lock(1, kL1, "a"), location_lock(1, kL2, "b")}), "a", "b");
}

TEST(LockCompilerContradiction, TimeWindowsWithNoCommonMinute) {
    // [480, 540) and [600, 660) are apart; [480, 540) and [540, 600) merely touch (end of one =
    // start of the other, so no minute is common): both clash.
    const ProblemInstance p = problem();
    expect_clash(compile(p, {time_lock(kS2, window(480, 540), "a"),
                             time_lock(kS2, window(600, 660), "b")}),
                 "a", "b");
    expect_clash(compile(p, {time_lock(kS2, window(480, 540), "a"),
                             time_lock(kS2, window(540, 600), "b")}),
                 "a", "b");
}

TEST(LockCompilerContradiction, TwoPositionsForOneScene) {
    const ProblemInstance p = problem();
    expect_clash(compile(p, {sequence_lock(kS0, 0, "a"), sequence_lock(kS0, 1, "b")}), "a", "b");
}

TEST(LockCompilerContradiction, TwoScenesAtOnePositionOfOneDay) {
    // S0 and S3 are both fixed to day 0 and both to position 0.
    const ProblemInstance p = problem();
    expect_clash(compile(p, {scene_lock(kS0, 0, "s0"), sequence_lock(kS0, 0, "p0"),
                             scene_lock(kS3, 0, "s3"), sequence_lock(kS3, 0, "p3")}),
                 "p0", "p3");
}

TEST(LockCompilerContradiction, PositionPastTheEndOfADayLock) {
    // Day 1 holds exactly one scene (S0), so its only position is 0. S0 at position 1 is
    // impossible; position 0 is fine (boundary).
    const ProblemInstance p = problem();
    expect_clash(compile(p, {day_lock(1, {kS0}, "dl"), sequence_lock(kS0, 1, "q")}), "dl", "q");
    EXPECT_TRUE(compile(p, {day_lock(1, {kS0}, "dl"), sequence_lock(kS0, 0, "q")}).ok());
}

TEST(LockCompilerContradiction, ActorWithNoSceneCannotWork) {
    // A3 is in no scene, so no scene of A3 can be shot on day 0.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {actor_lock(kA3, 0, "act")});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::Infeasible);
    EXPECT_NE(r.status().to_string().find("'act'"), std::string::npos);
}

TEST(LockCompilerContradiction, ActorLockOnADayNoSceneOfTheActorCanTake) {
    // A2's scenes are S1 and S2, both with domain days 0-2: day 3 takes neither.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {actor_lock(kA2, 3, "act")});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::Infeasible);
    EXPECT_NE(r.status().to_string().find("'act'"), std::string::npos);
    EXPECT_TRUE(compile(p, {actor_lock(kA2, 2, "act")}).ok());  // day 2: boundary of the domain
}

TEST(LockCompilerContradiction, ActorLockBlockedByADayLockThatExcludesTheirScenes) {
    // A2 must work on day 1, but day 1 holds only S0 (A1 only): S1 and S2 are shut out.
    const ProblemInstance p = problem();
    expect_clash(compile(p, {actor_lock(kA2, 1, "act"), day_lock(1, {kS0}, "only")}), "act",
                 "only");
}

TEST(LockCompilerContradiction, ScheduleLockAgainstASceneLockMovingAFrozenScene) {
    // Baseline day 0 holds S0; freezing day 0 and locking S0 to day 2 disagree.
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    expect_clash(compile(p, {schedule_lock(1, "frz"), scene_lock(kS0, 2, "mv")}, &base), "frz",
                 "mv");
}

TEST(LockCompilerContradiction, ScheduleLockAgainstASceneLockedIntoAFrozenDay) {
    // Day 0 is frozen as {S0, S3}; Scene lock puts S2 there too.
    const ProblemInstance p = problem();
    const Schedule base = baseline(p);
    expect_clash(compile(p, {schedule_lock(1, "frz"), scene_lock(kS2, 0, "in")}, &base), "frz",
                 "in");
}

// ---- Locks that do not make sense for this problem --------------------------------------------

TEST(LockCompilerErrors, DuplicateTagIsInvalid) {
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r =
        compile(p, {scene_lock(kS0, 0, "same"), scene_lock(kS3, 1, "same")});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(r.status().to_string().find("'same'"), std::string::npos);
}

TEST(LockCompilerErrors, DayOutsideTheHorizonIsInvalid) {
    // The horizon is days 0..3: day 4 is the first day past it (boundary), day 3 is fine.
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {scene_lock(kS0, 4, "late")});
    ASSERT_FALSE(r.ok());
    EXPECT_EQ(r.status().code(), StatusCode::InvalidArgument);
    EXPECT_NE(r.status().to_string().find("'late'"), std::string::npos);
    EXPECT_TRUE(compile(p, {scene_lock(kS0, 3, "last")}).ok());
    EXPECT_FALSE(compile(p, {day_lock(4, {}, "d")}).ok());
    EXPECT_FALSE(compile(p, {location_lock(4, kL1, "l")}).ok());
    EXPECT_FALSE(compile(p, {actor_lock(kA1, 4, "a")}).ok());
}

TEST(LockCompilerErrors, UnknownSceneLocationOrActorIsNotFound) {
    const ProblemInstance p = problem();  // 5 scenes (0..4), 2 locations, 3 actors
    EXPECT_EQ(compile(p, {scene_lock(SceneIdx{5}, 0, "s")}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(compile(p, {day_lock(0, {SceneIdx{9}}, "d")}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(compile(p, {location_lock(0, LocationIdx{2}, "l")}).status().code(),
              StatusCode::NotFound);
    EXPECT_EQ(compile(p, {actor_lock(ActorIdx{3}, 0, "a")}).status().code(), StatusCode::NotFound);
    EXPECT_EQ(compile(p, {time_lock(SceneIdx{5}, window(0, 60), "t")}).status().code(),
              StatusCode::NotFound);
    EXPECT_EQ(compile(p, {sequence_lock(SceneIdx{5}, 0, "q")}).status().code(),
              StatusCode::NotFound);
}

TEST(LockCompilerErrors, ScheduleLockNeedsAFittingBaseline) {
    const ProblemInstance p = problem();
    EXPECT_EQ(compile(p, {schedule_lock(1, "f")}, nullptr).status().code(),
              StatusCode::InvalidArgument);
    const Schedule wrong = Schedule::create(3, p.scene_count()).value();
    EXPECT_EQ(compile(p, {schedule_lock(1, "f")}, &wrong).status().code(),
              StatusCode::InvalidArgument);
    // The horizon has 4 days: freezing 4 is the most, 5 is too many (boundary).
    const Schedule base = baseline(p);
    EXPECT_TRUE(compile(p, {schedule_lock(4, "f")}, &base).ok());
    EXPECT_EQ(compile(p, {schedule_lock(5, "f")}, &base).status().code(),
              StatusCode::InvalidArgument);
}

// ---- mark_locked_slots ------------------------------------------------------------------------

TEST(LockCompiler, MarkLockedSlotsKeepsLockedScenesLockedAndLeavesTheRest) {
    // Locked: S0 and S3 (Day lock for day 0). The schedule has day 0 [S0, S3], day 1 [S2].
    // After marking: S0 and S3 slots have locked = true at the same positions and times;
    // S2's slot is unchanged (locked = false).
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {day_lock(0, {kS0, kS3}, "d")});
    ASSERT_TRUE(r.ok()) << r.status().to_string();
    Schedule s = Schedule::create(p.day_count(), p.scene_count()).value();
    ASSERT_TRUE(s.add_scene(DayIdx{0}, 0, Slot{kS0, 480, 540, false}).ok());
    ASSERT_TRUE(s.add_scene(DayIdx{0}, 1, Slot{kS3, 540, 600, false}).ok());
    ASSERT_TRUE(s.add_scene(DayIdx{1}, 0, Slot{kS2, 480, 540, false}).ok());
    ASSERT_TRUE(mark_locked_slots(r.value(), s).ok());
    EXPECT_EQ(s.slots_of(DayIdx{0})[0], (Slot{kS0, 480, 540, true}));
    EXPECT_EQ(s.slots_of(DayIdx{0})[1], (Slot{kS3, 540, 600, true}));
    EXPECT_EQ(s.slots_of(DayIdx{1})[0], (Slot{kS2, 480, 540, false}));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(LockCompiler, MarkLockedSlotsSkipsLockedScenesThatAreNotPlacedYet) {
    const ProblemInstance p = problem();
    const Result<CompiledLocks> r = compile(p, {scene_lock(kS1, 2, "s")});
    ASSERT_TRUE(r.ok());
    Schedule s = Schedule::create(p.day_count(), p.scene_count()).value();
    ASSERT_TRUE(mark_locked_slots(r.value(), s).ok());
    EXPECT_EQ(s.total_scenes(), 0);
}
