#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/result.hpp"

// Drop-and-pickup costing (docs/specs/cost-model.md, "Drop and pickup costing"; ADR 0013).
//
// For one actor, each gap between two of their working days is either HELD (the actor is paid a
// hold day for every shooting day of the gap) or RELEASED (the actor is let go and picked up
// again: a pickup fee plus any re-start cost, once per gap, whatever its length). The plan is the
// cheapest legal choice for every gap.
//
// Everything is integer: money is `Money` (minor units), days are `DayIdx`. No float, no double.

namespace cuecut::engine {

// The two options for a gap.
enum class GapChoice : std::uint8_t {
    Hold = 0,
    Release = 1,
};

// What `plan_drop_and_pickup` takes. One actor, one currency.
struct DropAndPickupInput {
    // External id of the actor; the resource of every line. Not empty.
    std::string actor_id;

    // The days the actor works. Valid days, strictly increasing, each one a shooting day.
    std::vector<DayIdx> days_worked;

    // Every day production shoots, of the whole schedule, not only this actor's. Valid days,
    // strictly increasing. A gap counts shooting days, so a weekend between two working days is
    // not part of the gap (cost-model.md, decision 3).
    std::vector<DayIdx> shooting_days;

    // `drop_and_pickup.allowed` of the actor. False: every gap is held.
    bool release_allowed = false;

    // `drop_and_pickup.min_release_days`: a gap shorter than this cannot be released. At least 1;
    // 1 means any gap may be released. (Not yet a field of `Actor`: TODO(M4-NEW), see ADR 0013.)
    std::int32_t min_release_days = 1;

    // One hold day. The hold cost of a gap is its length times this. Not negative.
    Money hold_day_rate;
    // Charged once per released gap. Not negative. Zero is a free pickup.
    Money pickup_fee;
    // Charged once per released gap, on top of the pickup fee. Not negative. Zero is none.
    Money restart_cost;
};

// What was decided for one gap.
struct GapDecision {
    // The working days either side: the gap is the shooting days strictly between them.
    DayIdx after_day;
    DayIdx before_day;
    // The shooting days of the gap, in order. Never empty.
    std::vector<DayIdx> days;
    // days.size(), as the spec's "length".
    std::int32_t length;
    // allowed and length >= min_release_days.
    bool release_permitted;
    // What the gap costs if held: length * hold_day_rate.
    Money hold_cost;
    // What it costs if released: pickup fee + re-start cost. Absent when release is not permitted.
    std::optional<Money> release_cost;
    // Release only when it is permitted and STRICTLY cheaper than holding; a tie is held.
    GapChoice choice;
    // The cost of the chosen option.
    Money amount;
};

// The result: one decision per gap, in day order, the total and the lines.
struct DropAndPickupPlan {
    // Gaps in day order. A pair of working days with no shooting day between them has no gap.
    std::vector<GapDecision> gaps;
    // Sum of every gap's `amount`. Zero for an actor with no gaps.
    Money total;
    // ACTOR_HOLD: one line per held shooting day, [d, d + 1), at the hold day rate.
    // ACTOR_PICKUP_FEE: one line per released gap over [first day, last day + 1), the pickup fee,
    //   and a second one, the re-start cost, when it is not zero.
    // In gap order. The lines sum to `total`.
    CostBreakdown breakdown;

    // The shooting days of the held gaps, in order: what a caller puts in `ActorWork::days_held`
    // when it prices holds through the `actor_hold` rule instead of this breakdown's hold lines.
    [[nodiscard]] std::vector<DayIdx> held_days() const;
};

// Chooses hold or release for every gap of the actor, by dynamic programming over their working
// days, and prices the result.
//
// InvalidArgument, with nothing returned, when
//   - the actor id is empty;
//   - `min_release_days` is below 1;
//   - the hold rate, the pickup fee or the re-start cost is negative, or they are not all in one
//     currency;
//   - `days_worked` or `shooting_days` has an invalid day or is not strictly increasing, or a
//     working day is not a shooting day;
//   - a cost or the total does not fit in int64 (never wrapped, never clamped).
// Hard constraints are not touched: whether the actor may be released at all is the input's
// `release_allowed`, never overridden.
[[nodiscard]] Result<DropAndPickupPlan> plan_drop_and_pickup(
    const DropAndPickupInput& input) noexcept;

}  // namespace cuecut::engine
