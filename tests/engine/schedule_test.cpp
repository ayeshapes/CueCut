#include "cuecut/engine/schedule.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace cuecut::engine;

// Reaches the private state so a test can break an invariant on purpose.
namespace cuecut::engine {
struct ScheduleTestAccess {
    static std::vector<ShootingDay>& days(Schedule& s) { return s.days_; }
    static std::vector<ScenePosition>& index(Schedule& s) { return s.index_; }
    static std::int32_t& total(Schedule& s) { return s.total_scenes_; }
};
}  // namespace cuecut::engine

namespace {

SceneIdx sc(int v) { return SceneIdx{v}; }
DayIdx dy(int v) { return DayIdx{v}; }

Slot slot(int scene, int start = 480, int end = 540, bool locked = false) {
    return Slot{sc(scene), start, end, locked};
}

Schedule make(int days, int scenes) { return Schedule::create(days, scenes).value(); }

void add(Schedule& s, int day, int position, Slot sl) {
    const Status status = s.add_scene(dy(day), position, sl);
    ASSERT_TRUE(status.ok()) << status.to_string();
}

std::vector<int> scenes_of(const Schedule& s, int day) {
    std::vector<int> out;
    for (const Slot& sl : s.slots_of(dy(day))) {
        out.push_back(sl.scene.value());
    }
    return out;
}

// ---- A naive model: days as vectors, every query by scanning ----
struct Model {
    std::vector<std::vector<Slot>> days;
    int scene_count;

    Model(int day_count, int scenes)
        : days(static_cast<std::size_t>(day_count)), scene_count(scenes) {}

    std::optional<std::pair<int, int>> find(int scene) const {
        for (std::size_t d = 0; d < days.size(); ++d) {
            for (std::size_t p = 0; p < days[d].size(); ++p) {
                if (days[d][p].scene.value() == scene) {
                    return std::pair{static_cast<int>(d), static_cast<int>(p)};
                }
            }
        }
        return std::nullopt;
    }
    int total() const {
        int n = 0;
        for (const auto& d : days) n += static_cast<int>(d.size());
        return n;
    }
};

// Builds a schedule from the model by adding slots in order: a history-free reference.
Schedule rebuild(const Model& model) {
    Schedule s = make(static_cast<int>(model.days.size()), model.scene_count);
    for (std::size_t d = 0; d < model.days.size(); ++d) {
        for (std::size_t p = 0; p < model.days[d].size(); ++p) {
            EXPECT_TRUE(
                s.add_scene(dy(static_cast<int>(d)), static_cast<int>(p), model.days[d][p]).ok());
        }
    }
    return s;
}

void expect_matches(const Schedule& s, const Model& model) {
    ASSERT_TRUE(s.check_consistency().ok()) << s.check_consistency().to_string();
    ASSERT_EQ(s.day_count(), static_cast<int>(model.days.size()));
    ASSERT_EQ(s.total_scenes(), model.total());
    for (std::size_t d = 0; d < model.days.size(); ++d) {
        const auto slots = s.slots_of(dy(static_cast<int>(d)));
        ASSERT_EQ(slots.size(), model.days[d].size()) << "day " << d;
        for (std::size_t p = 0; p < slots.size(); ++p) {
            ASSERT_EQ(slots[p], model.days[d][p]) << "day " << d << " pos " << p;
        }
    }
    for (int scene = 0; scene < model.scene_count; ++scene) {
        const auto expected = model.find(scene);
        const auto located = s.locate(sc(scene));
        ASSERT_EQ(located.has_value(), expected.has_value()) << "scene " << scene;
        EXPECT_EQ(s.is_scheduled(sc(scene)), expected.has_value());
        EXPECT_EQ(s.day_of(sc(scene)).has_value(), expected.has_value());
        if (expected.has_value()) {
            EXPECT_EQ(located->day.value(), expected->first) << "scene " << scene;
            EXPECT_EQ(located->position, expected->second) << "scene " << scene;
            EXPECT_EQ(s.day_of(sc(scene))->value(), expected->first);
            EXPECT_EQ(s.position_of(sc(scene)), std::optional<std::int32_t>{expected->second});
        }
    }
}

}  // namespace

// ---- Creation ----

TEST(Schedule, CreatesEmptyDaysAndRoomForScenes) {
    const Schedule s = make(5, 8);
    EXPECT_EQ(s.day_count(), 5);
    EXPECT_EQ(s.scene_count(), 8);
    EXPECT_EQ(s.total_scenes(), 0);
    for (int d = 0; d < 5; ++d) EXPECT_TRUE(s.slots_of(dy(d)).empty());
    EXPECT_FALSE(s.is_scheduled(sc(3)));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(Schedule, DefaultConstructedIsEmpty) {
    const Schedule s;
    EXPECT_EQ(s.day_count(), 0);
    EXPECT_EQ(s.scene_count(), 0);
    EXPECT_EQ(s.total_scenes(), 0);
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(Schedule, AcceptsZeroDaysOrZeroScenes) {
    EXPECT_TRUE(Schedule::create(0, 0).ok());
    EXPECT_TRUE(Schedule::create(3, 0).ok());
    EXPECT_TRUE(Schedule::create(0, 3).ok());
}

TEST(Schedule, RejectsNegativeCounts) {
    EXPECT_EQ(Schedule::create(-1, 3).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(Schedule::create(3, -1).status().code(), StatusCode::InvalidArgument);
}

// ---- add_scene ----

TEST(ScheduleAdd, InsertsAtTheFrontMiddleAndEnd) {
    Schedule s = make(2, 6);
    add(s, 0, 0, slot(1));  // [1]
    add(s, 0, 1, slot(2));  // [1,2]
    add(s, 0, 0, slot(3));  // [3,1,2]
    add(s, 0, 2, slot(4));  // [3,1,4,2]
    EXPECT_EQ(scenes_of(s, 0), (std::vector<int>{3, 1, 4, 2}));
    EXPECT_EQ(s.total_scenes(), 4);
    EXPECT_EQ(s.position_of(sc(3)), std::optional<std::int32_t>{0});
    EXPECT_EQ(s.position_of(sc(1)), std::optional<std::int32_t>{1});
    EXPECT_EQ(s.position_of(sc(4)), std::optional<std::int32_t>{2});
    EXPECT_EQ(s.position_of(sc(2)), std::optional<std::int32_t>{3});
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleAdd, KeepsTimesAndLockFlag) {
    Schedule s = make(1, 2);
    add(s, 0, 0, slot(0, 600, 660, true));
    const Slot stored = s.slots_of(dy(0))[0];
    EXPECT_EQ(stored, (Slot{sc(0), 600, 660, true}));
}

TEST(ScheduleAdd, OtherDaysAreUntouched) {
    Schedule s = make(3, 4);
    add(s, 1, 0, slot(0));
    add(s, 2, 0, slot(1));
    add(s, 1, 0, slot(2));
    EXPECT_EQ(scenes_of(s, 0), std::vector<int>{});
    EXPECT_EQ(scenes_of(s, 1), (std::vector<int>{2, 0}));
    EXPECT_EQ(scenes_of(s, 2), std::vector<int>{1});
    EXPECT_EQ(s.day_of(sc(1)), std::optional<DayIdx>{dy(2)});
}

TEST(ScheduleAdd, ASceneCannotBeInTwoPlaces) {
    Schedule s = make(3, 3);
    add(s, 0, 0, slot(1));
    // Same day, other day, other position: all refused.
    EXPECT_EQ(s.add_scene(dy(0), 1, slot(1)).code(), StatusCode::AlreadyExists);
    EXPECT_EQ(s.add_scene(dy(2), 0, slot(1)).code(), StatusCode::AlreadyExists);
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(1, 100, 200)).code(), StatusCode::AlreadyExists);
    EXPECT_EQ(s.total_scenes(), 1);
    EXPECT_EQ(scenes_of(s, 0), std::vector<int>{1});
    EXPECT_EQ(scenes_of(s, 2), std::vector<int>{});
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleAdd, RejectsABadDayPositionOrScene) {
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(0));
    const Schedule before = s;
    EXPECT_EQ(s.add_scene(dy(2), 0, slot(1)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.add_scene(DayIdx{}, 0, slot(1)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.add_scene(dy(0), -1, slot(1)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.add_scene(dy(0), 2, slot(1)).code(),
              StatusCode::InvalidArgument);  // day has 1 slot
    EXPECT_EQ(s.add_scene(dy(1), 1, slot(1)).code(), StatusCode::InvalidArgument);  // day has 0
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(3)).code(), StatusCode::InvalidArgument);  // scene 3 of 3
    EXPECT_EQ(s.add_scene(dy(0), 0, Slot{SceneIdx{}, 0, 60, false}).code(),
              StatusCode::InvalidArgument);
    EXPECT_EQ(s, before);
    EXPECT_FALSE(s.is_scheduled(sc(1)));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleAdd, RejectsBadTimes) {
    Schedule s = make(1, 1);
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(0, 600, 600)).code(),
              StatusCode::InvalidArgument);  // empty
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(0, 700, 600)).code(),
              StatusCode::InvalidArgument);  // reversed
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(0, -1, 60)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(0, 0, 1441)).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.total_scenes(), 0);
    EXPECT_TRUE(s.add_scene(dy(0), 0, slot(0, 1380, 1440)).ok());  // runs to midnight
}

TEST(ScheduleAdd, AcceptsTheFirstAndLastMinuteOfTheDay) {
    // 1440 minutes in a day (ADR 0002): [0,1) is the first minute, [1439,1440) the last.
    Schedule s = make(1, 2);
    EXPECT_TRUE(s.add_scene(dy(0), 0, slot(0, 0, 1)).ok());
    EXPECT_TRUE(s.add_scene(dy(0), 1, slot(1, 1439, 1440)).ok());
    EXPECT_EQ(s.total_scenes(), 2);
}

TEST(ScheduleAdd, AcceptsTheLastDayAndTheLastScene) {
    // 3 days are 0..2 and 4 scenes are 0..3: the highest valid index of each is accepted.
    Schedule s = make(3, 4);
    EXPECT_TRUE(s.add_scene(dy(2), 0, slot(3)).ok());
    EXPECT_EQ(s.locate(sc(3)), (std::optional<ScenePosition>{ScenePosition{dy(2), 0}}));
    EXPECT_EQ(s.add_scene(dy(3), 0, slot(0)).code(), StatusCode::InvalidArgument);  // day 3 of 3
    EXPECT_EQ(s.add_scene(dy(2), 1, slot(4)).code(), StatusCode::InvalidArgument);  // scene 4 of 4
}

TEST(ScheduleAdd, ToAScheduleWithNoDaysIsRejected) {
    Schedule s;
    EXPECT_EQ(s.add_scene(dy(0), 0, slot(0)).code(), StatusCode::InvalidArgument);
}

// ---- remove_scene ----

TEST(ScheduleRemove, ReturnsTheSlotAndClosesTheGap) {
    Schedule s = make(1, 5);
    add(s, 0, 0, slot(0, 100, 200));
    add(s, 0, 1, slot(1, 300, 400, true));
    add(s, 0, 2, slot(2));
    const Result<Slot> removed = s.remove_scene(sc(1));
    ASSERT_TRUE(removed.ok());
    EXPECT_EQ(removed.value(), (Slot{sc(1), 300, 400, true}));
    EXPECT_EQ(scenes_of(s, 0), (std::vector<int>{0, 2}));
    EXPECT_EQ(s.position_of(sc(2)), std::optional<std::int32_t>{1});
    EXPECT_FALSE(s.is_scheduled(sc(1)));
    EXPECT_EQ(s.total_scenes(), 2);
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleRemove, ASceneCanBeAddedAgainAfterwards) {
    Schedule s = make(2, 2);
    add(s, 0, 0, slot(0));
    ASSERT_TRUE(s.remove_scene(sc(0)).ok());
    add(s, 1, 0, slot(0));
    EXPECT_EQ(s.day_of(sc(0)), std::optional<DayIdx>{dy(1)});
}

TEST(ScheduleRemove, RejectsAnUnscheduledOrOutOfRangeSceneAndChangesNothing) {
    Schedule s = make(1, 3);
    add(s, 0, 0, slot(0));
    const Schedule before = s;
    EXPECT_EQ(s.remove_scene(sc(1)).status().code(), StatusCode::NotFound);
    EXPECT_EQ(s.remove_scene(sc(3)).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.remove_scene(SceneIdx{}).status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s, before);
    EXPECT_EQ(s.total_scenes(), 1);
}

// ---- move_scene ----

TEST(ScheduleMove, ToAnotherDayKeepsTheSlotUnchanged) {
    Schedule s = make(3, 4);
    add(s, 0, 0, slot(0));
    add(s, 0, 1, slot(1, 600, 700, true));
    add(s, 2, 0, slot(2));
    ASSERT_TRUE(s.move_scene(sc(1), dy(2), 1).ok());
    EXPECT_EQ(scenes_of(s, 0), std::vector<int>{0});
    EXPECT_EQ(scenes_of(s, 2), (std::vector<int>{2, 1}));
    EXPECT_EQ(s.slots_of(dy(2))[1], (Slot{sc(1), 600, 700, true}));
    EXPECT_EQ(s.locate(sc(1)), (std::optional<ScenePosition>{ScenePosition{dy(2), 1}}));
    EXPECT_EQ(s.total_scenes(), 3);
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleMove, ToTheFrontOfAnotherDayShiftsItsSlots) {
    Schedule s = make(2, 4);
    add(s, 0, 0, slot(0));
    add(s, 1, 0, slot(1));
    add(s, 1, 1, slot(2));
    ASSERT_TRUE(s.move_scene(sc(0), dy(1), 0).ok());
    EXPECT_EQ(scenes_of(s, 1), (std::vector<int>{0, 1, 2}));
    EXPECT_EQ(s.position_of(sc(2)), std::optional<std::int32_t>{2});
}

TEST(ScheduleMove, WithinADayCountsPositionsAfterTheSceneLeaves) {
    Schedule s = make(1, 4);
    for (int i = 0; i < 4; ++i) add(s, 0, i, slot(i));  // [0,1,2,3]
    ASSERT_TRUE(s.move_scene(sc(0), dy(0), 3).ok());    // to the end -> [1,2,3,0]
    EXPECT_EQ(scenes_of(s, 0), (std::vector<int>{1, 2, 3, 0}));
    ASSERT_TRUE(s.move_scene(sc(0), dy(0), 0).ok());  // back to the front
    EXPECT_EQ(scenes_of(s, 0), (std::vector<int>{0, 1, 2, 3}));
    ASSERT_TRUE(s.move_scene(sc(2), dy(0), 1).ok());  // -> [0,2,1,3]
    EXPECT_EQ(scenes_of(s, 0), (std::vector<int>{0, 2, 1, 3}));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleMove, ToItsOwnPlaceChangesNothing) {
    Schedule s = make(1, 3);
    for (int i = 0; i < 3; ++i) add(s, 0, i, slot(i));
    const Schedule before = s;
    ASSERT_TRUE(s.move_scene(sc(1), dy(0), 1).ok());
    EXPECT_EQ(s, before);
}

TEST(ScheduleMove, ARejectedMoveLeavesTheSceneWhereItWas) {
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(0));
    add(s, 0, 1, slot(1));
    const Schedule before = s;
    // Same day: after removal the day has 1 slot, so position 2 is out of range.
    EXPECT_EQ(s.move_scene(sc(0), dy(0), 2).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.move_scene(sc(0), dy(0), -1).code(), StatusCode::InvalidArgument);
    EXPECT_EQ(s.move_scene(sc(0), dy(1), 1).code(), StatusCode::InvalidArgument);  // day 1 is empty
    EXPECT_EQ(s.move_scene(sc(0), dy(2), 0).code(), StatusCode::InvalidArgument);  // no such day
    EXPECT_EQ(s.move_scene(sc(2), dy(1), 0).code(), StatusCode::NotFound);         // not scheduled
    EXPECT_EQ(s.move_scene(sc(3), dy(1), 0).code(), StatusCode::InvalidArgument);  // no such scene
    EXPECT_EQ(s, before);
    EXPECT_EQ(s.position_of(sc(0)), std::optional<std::int32_t>{0});
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleMove, DoesNotEnforceLocks) {
    // The container only stores the flag; honouring it is the optimizer's job.
    Schedule s = make(2, 1);
    add(s, 0, 0, slot(0, 480, 540, true));
    EXPECT_TRUE(s.move_scene(sc(0), dy(1), 0).ok());
    EXPECT_TRUE(s.slots_of(dy(1))[0].locked);
}

// ---- check_consistency notices a broken schedule ----
// Every other test only ever sees it say OK; these break one invariant each, by hand, and
// each corruption can only be caught by its own check.

TEST(ScheduleConsistency, DetectsASceneInTwoPlaces) {
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(0));
    add(s, 1, 0, slot(1));
    ScheduleTestAccess::days(s)[1].slots[0].scene = sc(0);  // scene 0 now in day 0 and day 1
    EXPECT_EQ(s.check_consistency().code(), StatusCode::Internal);
}

TEST(ScheduleConsistency, DetectsASlotWithASceneOutsideTheSchedule) {
    Schedule s = make(1, 3);
    add(s, 0, 0, slot(0));
    ScheduleTestAccess::days(s)[0].slots[0].scene = sc(3);  // only 0..2 exist
    EXPECT_EQ(s.check_consistency().code(), StatusCode::Internal);
}

TEST(ScheduleConsistency, DetectsAReverseIndexThatPointsAtTheWrongSlot) {
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(0));
    add(s, 0, 1, slot(1));
    ScheduleTestAccess::index(s)[1].position = 0;  // scene 1 is at position 1
    EXPECT_EQ(s.check_consistency().code(), StatusCode::Internal);
}

TEST(ScheduleConsistency, DetectsAReverseIndexEntryForAnUnplacedScene) {
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(0));
    ScheduleTestAccess::index(s)[2] = ScenePosition{dy(1), 0};  // scene 2 is not placed
    EXPECT_EQ(s.check_consistency().code(), StatusCode::Internal);
}

TEST(ScheduleConsistency, DetectsAWrongPlacedCount) {
    Schedule s = make(1, 3);
    add(s, 0, 0, slot(0));
    add(s, 0, 1, slot(1));
    ScheduleTestAccess::total(s) = 3;  // two scenes are placed
    EXPECT_EQ(s.check_consistency().code(), StatusCode::Internal);
}

TEST(ScheduleConsistency, IsOkAgainOnceTheCorruptionIsUndone) {
    Schedule s = make(1, 2);
    add(s, 0, 0, slot(0));
    ScheduleTestAccess::total(s) = 5;
    ASSERT_EQ(s.check_consistency().code(), StatusCode::Internal);
    ScheduleTestAccess::total(s) = 1;
    EXPECT_TRUE(s.check_consistency().ok());
}

// ---- Queries ----

TEST(ScheduleQueries, HasDayIsTrueExactlyForTheDaysOfTheSchedule) {
    const Schedule s = make(2, 1);
    EXPECT_TRUE(s.has_day(dy(0)));
    EXPECT_TRUE(s.has_day(dy(1)));
    EXPECT_FALSE(s.has_day(dy(2)));
    EXPECT_FALSE(s.has_day(DayIdx{}));
}

TEST(ScheduleDeathTest, SlotsOfTerminatesOnADayOutsideTheSchedule) {
    const Schedule s = make(2, 1);
    EXPECT_DEATH((void)s.slots_of(dy(2)), "");
    EXPECT_DEATH((void)s.slots_of(DayIdx{}), "");
}

TEST(ScheduleQueries, AnOutOfRangeSceneIsSimplyNotScheduled) {
    const Schedule s = make(1, 2);
    EXPECT_FALSE(s.day_of(sc(2)).has_value());
    EXPECT_FALSE(s.position_of(SceneIdx{}).has_value());
    EXPECT_FALSE(s.is_scheduled(sc(-5)));
}

TEST(ScheduleQueries, DaysExposesEveryDayInOrder) {
    Schedule s = make(3, 2);
    add(s, 1, 0, slot(0));
    ASSERT_EQ(s.days().size(), 3U);
    EXPECT_TRUE(s.days()[0].slots.empty());
    EXPECT_EQ(s.days()[1].slots.size(), 1U);
}

// ---- Equality, hash, copy ----

TEST(ScheduleEquality, EqualWhenDaysAndSlotsMatch) {
    Schedule a = make(2, 4);
    Schedule b = make(2, 4);
    EXPECT_EQ(a, b);
    add(a, 0, 0, slot(1));
    EXPECT_NE(a, b);
    add(b, 0, 0, slot(1));
    EXPECT_EQ(a, b);
    EXPECT_EQ(a.hash(), b.hash());
}

TEST(ScheduleEquality, EveryPartOfASlotMatters) {
    const auto with = [](Slot sl, int day = 0) {
        Schedule s = make(2, 3);
        EXPECT_TRUE(s.add_scene(dy(day), 0, sl).ok());
        return s;
    };
    const Schedule base = with(slot(1, 480, 540, false));
    for (const Schedule& other : {with(slot(2, 480, 540, false)), with(slot(1, 481, 540, false)),
                                  with(slot(1, 480, 541, false)), with(slot(1, 480, 540, true)),
                                  with(slot(1, 480, 540, false), 1)}) {
        EXPECT_NE(base, other);
        EXPECT_NE(base.hash(), other.hash());
    }
}

TEST(ScheduleEquality, OrderWithinADayMatters) {
    Schedule a = make(1, 2);
    Schedule b = make(1, 2);
    add(a, 0, 0, slot(0));
    add(a, 0, 1, slot(1));
    add(b, 0, 0, slot(1));
    add(b, 0, 1, slot(0));
    EXPECT_NE(a, b);
    EXPECT_NE(a.hash(), b.hash());
}

TEST(ScheduleEquality, DayCountMattersButTheSceneCountDoesNot) {
    EXPECT_NE(make(2, 3), make(3, 3));
    EXPECT_NE(make(2, 3).hash(), make(3, 3).hash());
    // The reverse index and its size are derived data, not identity (ADR 0003).
    EXPECT_EQ(make(2, 3), make(2, 9));
    EXPECT_EQ(make(2, 3).hash(), make(2, 9).hash());
}

TEST(ScheduleEquality, HistoryDoesNotMatter) {
    Schedule direct = make(2, 3);
    add(direct, 1, 0, slot(0));
    add(direct, 1, 1, slot(2));

    Schedule roundabout = make(2, 3);
    add(roundabout, 0, 0, slot(2));
    add(roundabout, 0, 1, slot(0));
    add(roundabout, 0, 2, slot(1));
    ASSERT_TRUE(roundabout.remove_scene(sc(1)).ok());
    ASSERT_TRUE(roundabout.move_scene(sc(2), dy(1), 0).ok());
    ASSERT_TRUE(roundabout.move_scene(sc(0), dy(1), 0).ok());
    ASSERT_TRUE(roundabout.move_scene(sc(2), dy(1), 1).ok());  // [0,2]
    EXPECT_EQ(direct, roundabout);
    EXPECT_EQ(direct.hash(), roundabout.hash());
}

TEST(ScheduleHash, IsFixedAcrossRunsAndPlatforms) {
    // Pinned values, computed independently with a Python FNV-1a over the same byte sequence.
    // If these change, every stored or compared hash changes with them.
    // FNV-1a: start at 14695981039346656037; for each byte: xor it in, multiply by
    // 1099511628211 (mod 2^64). Every value is a 32-bit integer fed as 4 bytes, low byte first.
    //   Schedule():  values [0]                      (0 days)
    //   s below:     values [2,                      (2 days)
    //                        1, 1,480,540,0,         (day 0: 1 slot; scene 1, 480, 540, unlocked)
    //                        1, 2,600,660,1]         (day 1: 1 slot; scene 2, 600, 660, locked)
    EXPECT_EQ(Schedule().hash(), 0x4D25767F9DCE13F5ULL);
    Schedule s = make(2, 3);
    add(s, 0, 0, slot(1, 480, 540, false));
    add(s, 1, 0, slot(2, 600, 660, true));
    EXPECT_EQ(s.hash(), 0x9D46A540A8F3DE08ULL);
    EXPECT_EQ(s.hash(), s.hash());
}

TEST(ScheduleHash, WorksWithStdUnorderedSet) {
    Schedule a = make(2, 3);
    Schedule b = a;
    add(b, 0, 0, slot(0));
    std::unordered_set<Schedule> set;
    set.insert(a);
    set.insert(b);
    set.insert(a);
    EXPECT_EQ(set.size(), 2U);
    EXPECT_EQ(set.count(b), 1U);
}

TEST(ScheduleCopy, IsIndependentAndKeepsTheReverseIndex) {
    Schedule original = make(2, 3);
    add(original, 0, 0, slot(0));
    add(original, 0, 1, slot(1));
    Schedule copy = original;
    ASSERT_TRUE(copy.move_scene(sc(0), dy(1), 0).ok());
    ASSERT_TRUE(copy.remove_scene(sc(1)).ok());

    EXPECT_EQ(scenes_of(original, 0), (std::vector<int>{0, 1}));
    EXPECT_EQ(original.day_of(sc(0)), std::optional<DayIdx>{dy(0)});
    EXPECT_TRUE(original.check_consistency().ok());
    EXPECT_EQ(copy.day_of(sc(0)), std::optional<DayIdx>{dy(1)});
    EXPECT_FALSE(copy.is_scheduled(sc(1)));
    EXPECT_TRUE(copy.check_consistency().ok());

    Schedule assigned;
    assigned = original;
    EXPECT_EQ(assigned, original);
    EXPECT_EQ(assigned.position_of(sc(1)), std::optional<std::int32_t>{1});
}

// ---- Randomized operations against the naive model ----

TEST(ScheduleRandom, OperationSequencesStayConsistentWithANaiveModel) {
    for (std::uint64_t seed : {1ULL, 2ULL, 3ULL, 4ULL, 5ULL}) {
        std::mt19937_64 rng(seed);
        const int day_count = 1 + static_cast<int>(rng() % 6);
        const int scene_count = 1 + static_cast<int>(rng() % 25);
        Schedule schedule = make(day_count, scene_count);
        Model model(day_count, scene_count);

        for (int step = 0; step < 600; ++step) {
            const int scene = static_cast<int>(rng() % static_cast<std::uint64_t>(scene_count));
            const int day = static_cast<int>(rng() % static_cast<std::uint64_t>(day_count));
            const Schedule before = schedule;
            Status status;

            switch (rng() % 3) {
                case 0: {  // add; position sometimes out of range on purpose
                    const int start = static_cast<int>(rng() % 1000);
                    const Slot sl{sc(scene), start, start + 1 + static_cast<int>(rng() % 400),
                                  rng() % 4 == 0};
                    const auto size =
                        static_cast<int>(model.days[static_cast<std::size_t>(day)].size());
                    const int position =
                        static_cast<int>(rng() % static_cast<std::uint64_t>(size + 2));
                    status = schedule.add_scene(dy(day), position, sl);
                    const bool scheduled = model.find(scene).has_value();
                    if (scheduled) {
                        EXPECT_EQ(status.code(), position > size ? StatusCode::InvalidArgument
                                                                 : StatusCode::AlreadyExists);
                    } else if (position > size) {
                        EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
                    } else {
                        EXPECT_TRUE(status.ok());
                        auto& slots = model.days[static_cast<std::size_t>(day)];
                        slots.insert(slots.begin() + position, sl);
                    }
                    break;
                }
                case 1: {  // remove
                    const Result<Slot> removed = schedule.remove_scene(sc(scene));
                    const auto found = model.find(scene);
                    if (found.has_value()) {
                        ASSERT_TRUE(removed.ok());
                        auto& slots = model.days[static_cast<std::size_t>(found->first)];
                        EXPECT_EQ(removed.value(), slots[static_cast<std::size_t>(found->second)]);
                        slots.erase(slots.begin() + found->second);
                    } else {
                        EXPECT_EQ(removed.status().code(), StatusCode::NotFound);
                    }
                    status = removed.status();
                    break;
                }
                default: {  // move
                    const auto found = model.find(scene);
                    const auto target_size =
                        static_cast<int>(model.days[static_cast<std::size_t>(day)].size()) -
                        (found.has_value() && found->first == day ? 1 : 0);
                    const int position = static_cast<int>(
                        rng() % static_cast<std::uint64_t>(std::max(target_size, 0) + 2));
                    status = schedule.move_scene(sc(scene), dy(day), position);
                    if (!found.has_value()) {
                        EXPECT_EQ(status.code(), StatusCode::NotFound);
                    } else if (position > target_size) {
                        EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
                    } else {
                        EXPECT_TRUE(status.ok());
                        auto& from = model.days[static_cast<std::size_t>(found->first)];
                        const Slot moved = from[static_cast<std::size_t>(found->second)];
                        from.erase(from.begin() + found->second);
                        auto& to = model.days[static_cast<std::size_t>(day)];
                        to.insert(to.begin() + position, moved);
                    }
                    break;
                }
            }
            if (!status.ok()) {
                ASSERT_EQ(schedule, before) << "a failed call changed the schedule, seed " << seed;
            }
            expect_matches(schedule, model);
            if (step % 50 == 0) {
                const Schedule fresh = rebuild(model);
                ASSERT_EQ(schedule, fresh);
                ASSERT_EQ(schedule.hash(), fresh.hash());
            }
            if (HasFatalFailure()) {
                return;
            }
        }
    }
}

TEST(ScheduleRandom, EqualSchedulesHaveEqualHashesAndDistinctOnesDiffer) {
    std::mt19937_64 rng(99);
    std::set<std::uint64_t> hashes;
    std::vector<Schedule> distinct;
    for (int i = 0; i < 300; ++i) {
        Schedule s = make(4, 12);
        for (int scene = 0; scene < 12; ++scene) {
            if (rng() % 3 == 0) continue;
            const int day = static_cast<int>(rng() % 4);
            const auto size = static_cast<int>(s.slots_of(dy(day)).size());
            const int start = static_cast<int>(rng() % 1000);
            ASSERT_TRUE(s.add_scene(dy(day),
                                    static_cast<int>(rng() % static_cast<std::uint64_t>(size + 1)),
                                    Slot{sc(scene), start, start + 30, rng() % 5 == 0})
                            .ok());
        }
        const Schedule copy = s;
        ASSERT_EQ(copy.hash(), s.hash());
        if (std::find(distinct.begin(), distinct.end(), s) == distinct.end()) {
            distinct.push_back(s);
            hashes.insert(s.hash());
        }
    }
    EXPECT_EQ(hashes.size(), distinct.size());  // no collisions among 300 random schedules
}
