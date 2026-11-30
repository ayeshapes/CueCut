#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// One scene placed on one day: which scene, and its time of day as minutes since midnight,
// half-open [start_minute, end_minute) within that day (ADR 0002). `locked` marks a placement
// the optimizer must not move; the Schedule only stores it (see below).
struct Slot {
    SceneIdx scene;
    std::int32_t start_minute = 0;
    std::int32_t end_minute = 0;
    bool locked = false;

    friend constexpr bool operator==(const Slot&, const Slot&) noexcept = default;
};

// One day of the schedule: its slots in running order. A day with no work has no slots.
struct ShootingDay {
    std::vector<Slot> slots;

    friend bool operator==(const ShootingDay&, const ShootingDay&) noexcept = default;
};

// Where a scene is: its day and its 0-based position in that day's slots.
struct ScenePosition {
    DayIdx day;
    std::int32_t position = 0;

    friend constexpr bool operator==(const ScenePosition&, const ScenePosition&) noexcept = default;
};

// A shooting schedule: a vector of days (position = DayIdx, ADR 0003), each a vector of slots.
// Every scene appears in AT MOST one slot of one day; the schedule enforces that, so a scene can
// never be in two places.
//
// A reverse index (scene -> day and position) is kept up to date by every mutator, so dayOf,
// positionOf, remove and move do not scan. It is derived data: it is not part of the schedule's
// identity (equality and hash look at the days only), and it is a plain vector indexed by
// SceneIdx, so copying a Schedule is copying a few vectors.
//
// The universe is fixed at creation: `day_count` days and scene indices 0..scene_count-1. The
// caller (the scheduling problem) knows both.
//
// What this class does NOT do: it does not check that slots in a day are ordered by time or do
// not overlap, that a scene fits its day, or that locks are respected (a locked slot can be moved
// or removed here). Those are the validator's and the neighbourhood moves' business; this is the
// container.
//
// Every mutator is all-or-nothing: on a returned error the schedule is unchanged.
// Mutators are not thread-safe; share a schedule read-only.
class Schedule {
public:
    // An empty schedule: no days, no scenes.
    Schedule() noexcept = default;

    // `day_count` empty days and room for scenes 0..scene_count-1, none placed.
    // InvalidArgument when either count is negative.
    [[nodiscard]] static Result<Schedule> create(std::int32_t day_count,
                                                 std::int32_t scene_count) noexcept;

    [[nodiscard]] std::int32_t day_count() const noexcept {
        return static_cast<std::int32_t>(days_.size());
    }
    [[nodiscard]] std::int32_t scene_count() const noexcept {
        return static_cast<std::int32_t>(index_.size());
    }
    // How many scenes are placed.
    [[nodiscard]] std::int32_t total_scenes() const noexcept { return total_scenes_; }

    // Inserts `slot` into `day` so that it ends up at `position` (0 = first, the day's current
    // slot count = last); later slots move one place down.
    // InvalidArgument when: `day` is not 0..day_count-1; `position` is outside
    // 0..slots-in-day; the scene is not 0..scene_count-1; the times are not a non-empty span
    // within one day (0 <= start < end <= 1440). AlreadyExists when the scene is already placed,
    // on any day.
    [[nodiscard]] Status add_scene(DayIdx day, std::int32_t position, Slot slot) noexcept;

    // Removes the scene's slot and returns it; later slots in its day move one place up.
    // InvalidArgument for a scene outside 0..scene_count-1, NotFound when it is not placed.
    [[nodiscard]] Result<Slot> remove_scene(SceneIdx scene) noexcept;

    // Moves the scene's slot, unchanged (same times, same lock flag), to `new_day`, so that it
    // ends up at `new_position` among that day's slots as they are AFTER the scene has left its
    // old place: 0..n where n is the day's slot count without this scene. Moving within a day
    // reorders it; moving to the place it already has changes nothing and succeeds.
    // Errors as add_scene for the day and position, and as remove_scene for the scene.
    [[nodiscard]] Status move_scene(SceneIdx scene, DayIdx new_day,
                                    std::int32_t new_position) noexcept;

    // The scene's day / position / both; nullopt when it is not placed. A scene index outside
    // 0..scene_count-1 is simply not placed here (same lenient reading as
    // TravelMatrix::has_leg).
    [[nodiscard]] std::optional<DayIdx> day_of(SceneIdx scene) const noexcept;
    [[nodiscard]] std::optional<std::int32_t> position_of(SceneIdx scene) const noexcept;
    [[nodiscard]] std::optional<ScenePosition> locate(SceneIdx scene) const noexcept;
    [[nodiscard]] bool is_scheduled(SceneIdx scene) const noexcept {
        return locate(scene).has_value();
    }

    // True when `day` is 0..day_count-1.
    [[nodiscard]] bool has_day(DayIdx day) const noexcept {
        return day.valid() && day.value() < day_count();
    }

    // The slots of a day, in order. Precondition: has_day(day); anything else terminates
    // (docs/specs/errors.md rule 6), like Graph::successors. The reference is valid until the
    // next mutation.
    [[nodiscard]] const std::vector<Slot>& slots_of(DayIdx day) const noexcept;

    // All days, position = day index.
    [[nodiscard]] const std::vector<ShootingDay>& days() const noexcept { return days_; }

    // Checks the invariants the mutators maintain: every placed scene is in range and appears
    // exactly once, the reverse index points at it, no index entry points at nothing, and
    // total_scenes matches. OK for every schedule built through this interface; it exists for
    // tests and for verifying a schedule rebuilt from external data. Internal when broken.
    [[nodiscard]] Status check_consistency() const noexcept;

    // A hash of the placements that is the SAME on every platform, compiler and run (FNV-1a over
    // the day count and every slot's fields, as fixed-width little-endian integers), unlike
    // std::hash on integers. Use it for visited-set and cache keys that must be reproducible
    // (ADR 0004). Equal schedules have equal hashes; different ones almost never do.
    [[nodiscard]] std::uint64_t hash() const noexcept;

    // Same days with the same slots, in the same order. The reverse index and the scene count
    // are derived data and do not take part.
    friend bool operator==(const Schedule& a, const Schedule& b) noexcept {
        return a.days_ == b.days_;
    }

private:
    Schedule(std::int32_t day_count, std::int32_t scene_count);

    // Test-only access to the private state, so the tests can break an invariant on purpose
    // and prove check_consistency() notices (defined in tests/engine/schedule_test.cpp).
    friend struct ScheduleTestAccess;

    [[nodiscard]] bool scene_in_range(SceneIdx scene) const noexcept {
        return scene.valid() && scene.value() < scene_count();
    }
    // Rewrites the reverse index of every slot of `day` from `from` on.
    void reindex_day(DayIdx day, std::size_t from) noexcept;

    std::vector<ShootingDay> days_;
    // Indexed by SceneIdx: the scene's day and position; an invalid day means "not placed".
    std::vector<ScenePosition> index_;
    std::int32_t total_scenes_ = 0;
};

}  // namespace cuecut::engine

template <>
struct std::hash<cuecut::engine::Schedule> {
    std::size_t operator()(const cuecut::engine::Schedule& schedule) const noexcept {
        return static_cast<std::size_t>(schedule.hash());
    }
};
