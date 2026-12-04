#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/travel_matrix.hpp"

// Company move costing (docs/specs/cost-model.md, "Company moves"; ADR 0014).
//
// A company move happens when two consecutive scenes on the SAME day are at different locations.
// It costs the travel time between the two locations, converted to a charge by a rate per hour,
// plus a fixed charge per move. The travel time comes from the travel CLOSURE (shortest_path.hpp),
// so a shorter route through a third location is the one priced.
//
// Everything is integer: money is `Money` (minor units), time is whole minutes, days are `DayIdx`.
// No float, no double.

namespace cuecut::engine {

// How a move is charged. One currency; this is the currency of the plan.
struct CompanyMoveRates {
    // The charge for one hour of travel, in minor units. Not negative. A move of m minutes is
    // charged rate * m / 60, rounded half up to a whole minor unit once per move. Zero is a free
    // journey.
    Money rate_per_hour;
    // Charged once per move, on top of the travel charge. Not negative. Zero is none.
    Money fixed_charge;
};

// One company move, priced.
struct CompanyMove {
    // The day of the move, and the two consecutive scenes of that day it happens between.
    DayIdx day;
    SceneIdx from_scene;
    SceneIdx to_scene;
    // Where the two scenes are. They differ.
    LocationIdx from_location;
    LocationIdx to_location;
    // The closure's travel time from `from_location` to `to_location`. Not negative.
    std::int32_t travel_minutes;
    // rate_per_hour * travel_minutes / 60, rounded half up.
    Money travel_charge;
    // The fixed charge per move.
    Money fixed_charge;
    // travel_charge + fixed_charge.
    Money amount;
};

// The moves of a schedule, the total and the lines.
struct CompanyMovePlan {
    // Every move, by day and then in running order within the day.
    std::vector<CompanyMove> moves;
    // Sum of every move's `amount`. Zero for a schedule with no move.
    Money total;
    // One COMPANY_MOVE line per move, in the same order, over the single day [d, d + 1), charged
    // to the location moved TO (cost-model.md, decision 4), with the amount of the move. The
    // lines sum to `total`. A free move (amount 0) still has its line, so the move is visible.
    CostBreakdown breakdown;
};

// The rates and the travel matrix are inputs here because the instance (and its JSON) carries
// neither. The schedule-wide evaluator (`CostProfile`, cost_evaluator.hpp, M4-10) constructs one
// of these from its own `travel` and `move_rates`.
// TODO(M4-NEW): read the rates and the matrix from the instance JSON, so a profile need not be
// built by hand.
//
// Prices the company moves of schedules. Built once from the STATED travel matrix: the closure is
// computed once here, never per schedule, and no schedule is ever priced from a matrix that has
// not been closed.
//
// Read-only after creation, so one instance may be shared between threads.
class CompanyMoveCosting {
public:
    // Closes `stated` under shortest paths (`travel_closure`) and keeps the closure and `rates`.
    //
    // InvalidArgument when the rate or the fixed charge is negative, when the two are not in one
    // currency, and whatever `travel_closure` reports (a closed duration or cost that does not
    // fit). Only the matrix's DURATIONS are used: a leg's own `cost` is not a move charge and is
    // ignored, and the matrix's currency need not be the rates' currency.
    [[nodiscard]] static Result<CompanyMoveCosting> create(const TravelMatrix& stated,
                                                           const CompanyMoveRates& rates) noexcept;

    // Finds every pair of consecutive scenes of a day that are at different locations and prices
    // each by the closure. A pair at one location is not a move. The last scene of one day and
    // the first of the next are on different days and are never a pair.
    //
    // NotFound, with no plan, when one or more moves have NO known travel time (the closure has
    // no route, in that direction, between the two locations): never a free move. The message
    // says how many moves cannot be priced and the context names the first, by day, locations
    // and scenes. InvalidArgument when the schedule is not for this instance (a different number
    // of scenes), when the matrix does not cover exactly the instance's locations, or when a
    // charge, a move's amount or the total does not fit in int64 (never wrapped, never
    // clamped). The product rate * minutes must also fit, even when the quotient would.
    //
    // Deterministic: the result depends only on the schedule, the instance and the rates.
    [[nodiscard]] Result<CompanyMovePlan> price(const Schedule& schedule,
                                                const ProblemInstance& instance) const noexcept;

private:
    CompanyMoveCosting(TravelMatrix closure, CompanyMoveRates rates)
        : closure_(std::move(closure)), rates_(rates) {}

    TravelMatrix closure_;
    CompanyMoveRates rates_;
};

}  // namespace cuecut::engine
