#pragma once

#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

// Location fees (docs/specs/cost-model.md, "Location fees"; ADR 0016).
//
// A location is paid for every shooting day on which at least one scene is shot there: one flat
// fee per location and day, whatever the number of scenes and their length. The charge is a
// `LOCATION` line of a `CostBreakdown`: money only, never a penalty.
//
// Everything is integer: money is `Money` (minor units), days are `DayIdx`. No float, no double.

namespace cuecut::engine {

// What one location costs for a day it is used.
struct LocationFee {
    // Index into the instance's locations. Must be valid (not negative).
    LocationIdx location;
    // Minor units, not negative, in the costing's currency. Zero is "free" and still gets its
    // (zero) line, so the use is visible.
    Money fee_per_day;
};

// One location on one day.
struct LocationDayCharge {
    DayIdx day;
    LocationIdx location;
    Money amount;
};

// The location charges of a schedule: who, when, the total, the lines.
struct LocationFeePlan {
    // One charge per location and shooting day on which it is used, by day and then by location
    // index.
    std::vector<LocationDayCharge> charges;
    // Sum of every charge. Zero for a schedule with no scene.
    Money total;
    // One LOCATION line per charge, in the same order, over the single day [d, d + 1), charged to
    // the location (external id). The lines sum to `total`.
    CostBreakdown breakdown;
};

// Prices the location use of schedules. Read-only after creation, so one instance may be shared
// between threads.
class LocationFees {
public:
    // `currency` is the currency of every plan; each fee must be in it.
    //
    // InvalidArgument when a fee's location index is not valid, its amount is negative or not in
    // `currency`. AlreadyExists, with context naming the index, when two fees are for one
    // location. No fees at all is valid: then any use of a location is an error at pricing.
    [[nodiscard]] static Result<LocationFees> create(Currency currency,
                                                     std::vector<LocationFee> fees) noexcept;

    // Finds every location used on every shooting day and charges its fee.
    //
    // InvalidArgument when the schedule is not for this instance (a different number of scenes
    // or of days) or when a total does not fit in int64 (never wrapped, never clamped). NotFound
    // when a fee is for a location the instance does not have, and when a location is used and has
    // no fee (never a free location): the message says how many location-days cannot be priced
    // and the context names the first.
    //
    // Deterministic: the result depends only on the schedule, the instance and the fees.
    [[nodiscard]] Result<LocationFeePlan> price(const Schedule& schedule,
                                                const ProblemInstance& instance) const noexcept;

private:
    LocationFees(Currency currency, std::vector<LocationFee> fees)
        : currency_(currency), fees_(std::move(fees)) {}

    Currency currency_;
    // Sorted by location index, one per location.
    std::vector<LocationFee> fees_;
};

}  // namespace cuecut::engine
