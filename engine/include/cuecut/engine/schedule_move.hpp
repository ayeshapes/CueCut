#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

// Neighbourhood moves on a Schedule: the moves that delta evaluation (P2) prices.
//
//   Relocate  take `scene` out of its place and put it on `to_day` so that it ends up at
//             `to_position` among that day's slots AS THEY ARE AFTER THE SCENE HAS LEFT (the same
//             reading as Schedule::move_scene, 0..n with n = the day's slot count without it).
//             The slot keeps its times and lock flag.
//   Swap      `a` takes the day and position of `b`, and `b` those of `a`. Each slot keeps its own
//             times and lock flag. Works on one day or on two.
//
// Both only reorder what the Schedule already holds. Whether the result is LEGAL (time order, no
// overlap, calendar, locks, hard constraints) is NOT decided here: Schedule is the container and
// says so. Legality is the caller's check, reported apart from any cost.
//
// Every move has an exact inverse, which apply_move returns: apply, then apply the inverse, and
// the schedule is equal to the original (days, slots, order, lock flags, hash, reverse index).
namespace cuecut::engine {

struct Relocate {
    SceneIdx scene;
    DayIdx to_day;
    std::int32_t to_position = 0;

    friend constexpr bool operator==(const Relocate&, const Relocate&) noexcept = default;
};

struct Swap {
    SceneIdx a;
    SceneIdx b;

    friend constexpr bool operator==(const Swap&, const Swap&) noexcept = default;
};

using Move = std::variant<Relocate, Swap>;

// Applies `move` and returns its inverse. All-or-nothing: on an error the schedule is unchanged.
//   InvalidArgument  a day or position outside the schedule, a scene outside the universe, or a
//                    swap of a scene with itself;
//   NotFound         a scene of the move is not placed.
// Applying a Relocate to the place the scene already has succeeds and changes nothing.
[[nodiscard]] Result<Move> apply_move(Schedule& schedule, const Move& move) noexcept;

// Applies `inverse`, a value returned by apply_move for the schedule's current state.
// Same as apply_move; the result (the move again) is rarely needed.
[[nodiscard]] inline Status undo_move(Schedule& schedule, const Move& inverse) noexcept {
    const Result<Move> undone = apply_move(schedule, inverse);
    return undone.ok() ? Status{} : undone.status();
}

// The days whose slots `move` changes when applied to `schedule` as it is NOW: sorted by day
// index, no duplicates (one or two days). The scenes the move touches are the ones it names.
// Errors as apply_move for the scenes (nothing is changed).
[[nodiscard]] Result<std::vector<DayIdx>> affected_days(const Schedule& schedule,
                                                        const Move& move) noexcept;

}  // namespace cuecut::engine
