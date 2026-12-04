#include "cuecut/engine/schedule_move.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <optional>
#include <random>
#include <vector>

namespace cuecut::engine {
namespace {

constexpr std::int32_t kDays = 5;
constexpr std::int32_t kScenes = 12;

Slot slot(std::int32_t scene, std::int32_t start) {
    return Slot{SceneIdx{scene}, start, start + 50, false};
}

// 5 days, 12 scenes. Scene i goes to day i % 5 at position i / 5, so
//   day0: 0 5 10   day1: 1 6 11   day2: 2 7   day3: 3 8   day4: 4 9
Schedule sample() {
    Schedule s = Schedule::create(kDays, kScenes).value();
    for (std::int32_t i = 0; i < kScenes; ++i) {
        Slot sl = slot(i, 60 * (i / kDays));
        sl.locked = (i == 7);  // one locked slot, so the flag has to survive moves
        EXPECT_TRUE(s.add_scene(DayIdx{i % kDays}, i / kDays, sl).ok());
    }
    return s;
}

std::vector<std::int32_t> scenes_of(const Schedule& s, std::int32_t day) {
    std::vector<std::int32_t> out;
    for (const Slot& sl : s.slots_of(DayIdx{day})) {
        out.push_back(sl.scene.value());
    }
    return out;
}

using V = std::vector<std::int32_t>;

TEST(ScheduleMoveTest, RelocateToAnotherDay) {
    Schedule s = sample();
    const Result<Move> inv = apply_move(s, Relocate{SceneIdx{5}, DayIdx{2}, 1});
    ASSERT_TRUE(inv.ok());
    EXPECT_EQ(scenes_of(s, 0), (V{0, 10}));
    EXPECT_EQ(scenes_of(s, 2), (V{2, 5, 7}));
    EXPECT_EQ(inv.value(), (Move{Relocate{SceneIdx{5}, DayIdx{0}, 1}}));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleMoveTest, RelocateWithinDayReorders) {
    Schedule s = sample();
    ASSERT_TRUE(apply_move(s, Relocate{SceneIdx{0}, DayIdx{0}, 2}).ok());
    EXPECT_EQ(scenes_of(s, 0), (V{5, 10, 0}));
}

TEST(ScheduleMoveTest, RelocateToPlaceItHasChangesNothing) {
    Schedule s = sample();
    const Schedule before = s;
    ASSERT_TRUE(apply_move(s, Relocate{SceneIdx{6}, DayIdx{1}, 1}).ok());
    EXPECT_EQ(s, before);
}

TEST(ScheduleMoveTest, SwapOnTwoDays) {
    Schedule s = sample();
    ASSERT_TRUE(apply_move(s, Swap{SceneIdx{5}, SceneIdx{8}}).ok());  // day0 pos1 <-> day3 pos1
    EXPECT_EQ(scenes_of(s, 0), (V{0, 8, 10}));
    EXPECT_EQ(scenes_of(s, 3), (V{3, 5}));
    EXPECT_TRUE(s.check_consistency().ok());
}

TEST(ScheduleMoveTest, SwapOnOneDayEitherOrder) {
    Schedule s = sample();
    ASSERT_TRUE(apply_move(s, Swap{SceneIdx{0}, SceneIdx{10}}).ok());
    EXPECT_EQ(scenes_of(s, 0), (V{10, 5, 0}));
    Schedule t = sample();
    ASSERT_TRUE(apply_move(t, Swap{SceneIdx{10}, SceneIdx{0}}).ok());
    EXPECT_EQ(t, s);
}

TEST(ScheduleMoveTest, SwapKeepsEachSlotsTimesAndLock) {
    Schedule s = sample();
    ASSERT_TRUE(apply_move(s, Swap{SceneIdx{2}, SceneIdx{7}}).ok());  // 7 is locked, start 60
    const Slot& moved = s.slots_of(DayIdx{2})[1];
    EXPECT_EQ(moved.scene, SceneIdx{2});
    EXPECT_EQ(moved.start_minute, 0);
    EXPECT_FALSE(moved.locked);
    const Slot& other = s.slots_of(DayIdx{2})[0];
    EXPECT_EQ(other.scene, SceneIdx{7});
    EXPECT_EQ(other.start_minute, 60);
    EXPECT_TRUE(other.locked);
}

TEST(ScheduleMoveTest, ErrorsLeaveTheScheduleUnchanged) {
    Schedule s = sample();
    const Schedule before = s;
    EXPECT_FALSE(apply_move(s, Relocate{SceneIdx{0}, DayIdx{9}, 0}).ok());  // no such day
    EXPECT_FALSE(apply_move(s, Relocate{SceneIdx{0}, DayIdx{1}, 9}).ok());  // no such position
    EXPECT_FALSE(apply_move(s, Swap{SceneIdx{3}, SceneIdx{3}}).ok());       // itself
    EXPECT_FALSE(apply_move(s, Swap{SceneIdx{3}, SceneIdx{99}}).ok());      // outside universe
    EXPECT_EQ(s, before);

    Schedule partial = Schedule::create(kDays, kScenes).value();
    ASSERT_TRUE(partial.add_scene(DayIdx{0}, 0, slot(0, 0)).ok());
    const Schedule partial_before = partial;
    EXPECT_FALSE(apply_move(partial, Relocate{SceneIdx{1}, DayIdx{0}, 0}).ok());  // not placed
    EXPECT_FALSE(apply_move(partial, Swap{SceneIdx{0}, SceneIdx{1}}).ok());       // not placed
    EXPECT_EQ(partial, partial_before);
}

TEST(ScheduleMoveTest, AffectedDays) {
    const Schedule s = sample();
    EXPECT_EQ(affected_days(s, Relocate{SceneIdx{5}, DayIdx{2}, 0}).value(),
              (std::vector<DayIdx>{DayIdx{0}, DayIdx{2}}));
    EXPECT_EQ(affected_days(s, Relocate{SceneIdx{5}, DayIdx{0}, 0}).value(),
              (std::vector<DayIdx>{DayIdx{0}}));
    EXPECT_EQ(affected_days(s, Swap{SceneIdx{8}, SceneIdx{1}}).value(),
              (std::vector<DayIdx>{DayIdx{1}, DayIdx{3}}));
    EXPECT_FALSE(affected_days(s, Relocate{SceneIdx{5}, DayIdx{9}, 0}).ok());
}

// A random legal-by-construction move for the current state. Plain modulo on a seeded
// mt19937_64, never std::*_distribution, so the sequence is the same on every platform.
Move random_move(const Schedule& s, std::mt19937_64& rng) {
    if (rng() % 2 == 0) {
        const SceneIdx scene{static_cast<std::int32_t>(rng() % kScenes)};
        const DayIdx day{static_cast<std::int32_t>(rng() % kDays)};
        std::int32_t n = static_cast<std::int32_t>(s.slots_of(day).size());
        if (s.day_of(scene) == day) {
            --n;  // positions count the day without the scene
        }
        return Relocate{scene, day, static_cast<std::int32_t>(rng() % (n + 1))};
    }
    const std::int32_t a = static_cast<std::int32_t>(rng() % kScenes);
    std::int32_t b = static_cast<std::int32_t>(rng() % (kScenes - 1));
    if (b >= a) {
        ++b;
    }
    return Swap{SceneIdx{a}, SceneIdx{b}};
}

std::uint64_t run_walk(std::uint64_t seed, int moves) {
    std::mt19937_64 rng{seed};
    Schedule s = sample();
    for (int i = 0; i < moves; ++i) {
        const Move move = random_move(s, rng);
        const Schedule before = s;
        const std::uint64_t hash_before = s.hash();

        const Result<Move> inverse = apply_move(s, move);
        EXPECT_TRUE(inverse.ok()) << "move " << i;
        if (!inverse.ok()) {
            return 0;
        }
        EXPECT_TRUE(s.check_consistency().ok()) << "move " << i;
        EXPECT_EQ(s.total_scenes(), kScenes);

        if (const auto* r = std::get_if<Relocate>(&move)) {
            EXPECT_EQ(s.locate(r->scene), (ScenePosition{r->to_day, r->to_position}));
        } else {
            const auto& w = std::get<Swap>(move);
            EXPECT_EQ(s.locate(w.a), before.locate(w.b));
            EXPECT_EQ(s.locate(w.b), before.locate(w.a));
        }

        if (!undo_move(s, inverse.value()).ok()) {
            ADD_FAILURE() << "undo failed at move " << i;
            return 0;
        }
        EXPECT_EQ(s, before) << "move " << i;  // exact: days, slots, order, locks
        EXPECT_EQ(s.hash(), hash_before) << "move " << i;
        EXPECT_TRUE(s.check_consistency().ok());

        if (i % 2 == 0) {  // walk on, so later moves see varied states
            EXPECT_TRUE(apply_move(s, move).ok());
        }
    }
    return s.hash();
}

TEST(ScheduleMoveTest, ApplyThenUndoRestoresExactlyOver5000SeededMoves) {
    run_walk(20260603, 5000);
}

TEST(ScheduleMoveTest, SameSeedSameWalk) { EXPECT_EQ(run_walk(7, 1000), run_walk(7, 1000)); }

}  // namespace
}  // namespace cuecut::engine
