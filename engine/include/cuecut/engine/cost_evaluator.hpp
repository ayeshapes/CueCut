#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "cuecut/engine/company_moves.hpp"
#include "cuecut/engine/constraint.hpp"
#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/location_fees.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/overtime.hpp"
#include "cuecut/engine/payment_rule.hpp"
#include "cuecut/engine/payment_rule_registry.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/engine/travel_matrix.hpp"

// The full schedule cost (docs/specs/cost-model.md, "Full schedule cost"; ADR 0016).
//
// `cost(problem, constraints, schedule, profile)` prices a COMPLETE schedule into two separate
// results that are never added together: a `CostBreakdown`, which is money (integer minor units),
// and a `PenaltyTotal`, which is unitless preference points and is empty until v0.5.
//
// Anything that has a real price is counted once, in the monetary breakdown:
//   - an actor's pay for the days worked and for the days held comes from the payment rules the
//     profile names, run through the registry;
//   - whether a gap between two working days is held or released comes from the drop-and-pickup
//     program; a held gap is priced by the hold rule, a released gap by its pickup fee and
//     re-start cost, and the program's own hold lines are not copied (they would pay the same
//     days twice);
//   - location use, company moves and overtime are priced by `LocationFees`,
//     `CompanyMoveCosting` and `OvertimeCosting`;
//   - an actor's overtime is priced by exactly one source (see `ActorPricing::overtime`).
// None of it is ever a penalty.
//
// Everything is integer: money is `Money` (minor units), time is whole minutes, days are `DayIdx`.
// No float, no double.

namespace cuecut::engine {

// How an actor's overtime is paid when the CALENDAR prices it: the actor's own hourly rate, and a
// whole-percentage multiplier of at least 100 (150 is time and a half).
struct OvertimeRate {
    Money hourly_rate;
    std::int64_t multiplier_percent;
};

// Everything the evaluator needs to price one actor. An actor who is on call in a schedule needs
// one; an actor with no scene needs none.
struct ActorPricing {
    // Index into the instance's actors. Must be valid (not negative).
    ActorIdx actor;

    // The working-day rule: a config that `PaymentRuleRegistry::load_config` accepted, for a rule
    // that prices worked days (`flat_daily`, `hourly`, `hourly_overtime`, or one added later).
    PaymentConfig working;

    // The hold rule: a config of type `actor_hold`. An actor who is never held is given
    // `paid: false`, never no config, so that an unpaid hold is a decision and not a gap.
    PaymentConfig hold;

    // What releasing the actor for a gap costs, once per released gap: the pickup fee, and a
    // re-start cost on top. Not negative, zero for none. They matter only when the instance lets
    // the actor be released (`Actor::drop_and_pickup().allowed`).
    Money pickup_fee;
    Money restart_cost;

    // `drop_and_pickup.min_release_days`: a gap shorter than this is held. At least 1.
    std::int32_t min_release_days = 1;

    // Present: the calendar prices this actor's overtime (`OvertimeCosting`) and the working-day
    // rule must not (it must be `flat_daily`, or a rule that does not emit OVERTIME lines).
    // Absent: the working-day rule prices the overtime itself, which only `hourly` (every minute on
    // call at straight time) and `hourly_overtime` do. Any other rule with no terms would leave the
    // overtime free, so `CostProfile::create` refuses it; a rule type that prices overtime itself
    // AND has terms would pay it twice, so `cost` refuses a day on which it does.
    std::optional<OvertimeRate> overtime;
};

// The pricing configuration of a project: the "profile" of `cost`. Built once and read-only
// afterwards, so one profile may be shared between threads and between evaluations. The closure of
// the travel matrix is computed here, once, and never per schedule.
//
// This is not the API's scheduling profile (a named constraint set): it holds prices, not rules
// about what a schedule may be.
class CostProfile {
public:
    struct Spec {
        // The currency of every amount in the profile and of every breakdown it prices.
        Currency currency;
        // The rules the configs were loaded with. Shared, so the profile outlives the caller's
        // handle. Must not be null.
        std::shared_ptr<const PaymentRuleRegistry> registry;
        std::vector<ActorPricing> actors;
        std::vector<LocationFee> locations;
        // The STATED travel matrix; `CompanyMoveCosting` closes it.
        TravelMatrix travel;
        CompanyMoveRates move_rates;
    };

    // InvalidArgument when:
    //   - the registry is null;
    //   - an actor or location index is not valid, an amount is negative or in another currency
    //     (a config's currency included), `min_release_days` is below 1, an overtime multiplier is
    //     below 100;
    //   - a `hold` config is not of type `actor_hold`;
    //   - an actor's overtime is not priced exactly once: it has terms and a working rule that
    //     pays every minute on call (`hourly`) or prices overtime (`hourly_overtime`), or it has no
    //     terms and a working rule that does neither;
    //   - and whatever `CompanyMoveCosting::create` reports (rates, travel matrix).
    // AlreadyExists, with the index in the context, when two entries are for one actor or one
    // location.
    [[nodiscard]] static Result<CostProfile> create(Spec spec) noexcept;

    [[nodiscard]] const Currency& currency() const noexcept { return currency_; }
    [[nodiscard]] const PaymentRuleRegistry& registry() const noexcept { return *registry_; }

    // The pricing of `actor`, or nullptr.
    [[nodiscard]] const ActorPricing* find_actor(ActorIdx actor) const noexcept;

    // True when the working-day rule of `actor` prices their overtime (the actor has no terms);
    // false for an actor with terms and for an actor the profile does not have.
    [[nodiscard]] bool working_rule_prices_overtime(ActorIdx actor) const noexcept;

    [[nodiscard]] const LocationFees& location_fees() const noexcept { return location_fees_; }
    [[nodiscard]] const CompanyMoveCosting& company_moves() const noexcept {
        return company_moves_;
    }
    [[nodiscard]] const OvertimeCosting& overtime() const noexcept { return overtime_; }

private:
    CostProfile(Currency currency, std::shared_ptr<const PaymentRuleRegistry> registry,
                std::vector<ActorPricing> actors, LocationFees location_fees,
                CompanyMoveCosting company_moves, OvertimeCosting overtime)
        : currency_(currency),
          registry_(std::move(registry)),
          actors_(std::move(actors)),
          location_fees_(std::move(location_fees)),
          company_moves_(std::move(company_moves)),
          overtime_(std::move(overtime)) {}

    Currency currency_;
    std::shared_ptr<const PaymentRuleRegistry> registry_;
    // Sorted by actor index, one per actor.
    std::vector<ActorPricing> actors_;
    LocationFees location_fees_;
    CompanyMoveCosting company_moves_;
    OvertimeCosting overtime_;
};

// Preference penalties: unitless points from soft constraints, never `Money`. A separate type so
// that it cannot be summed into a monetary total, and so that no price is also a penalty.
//
// EMPTY until v0.5: nothing scores a soft constraint yet, so `points` is always 0. The soft
// constraints whose subject has a real price (`OVERTIME`, `COMPANY_MOVES`, the hold days of
// `ACTOR_IDLE_TIME`) must never score what the breakdown already prices.
struct PenaltyTotal {
    std::int64_t points = 0;

    [[nodiscard]] bool empty() const noexcept { return points == 0; }

    friend bool operator==(const PenaltyTotal&, const PenaltyTotal&) noexcept = default;
};

// What `cost` returns.
struct ScheduleCost {
    // Money: the lines of every component, in the profile's currency. Its `total()` is the
    // schedule's monetary cost, and it is known to fit in int64.
    CostBreakdown monetary;
    // Empty until v0.5.
    PenaltyTotal penalty;
};

// Prices a complete schedule.
//
// Errors, with nothing returned:
//   ConstraintViolation  a scene of the instance is not placed (the message says how many and the
//                        context names every one), or a day breaks the calendar's limits
//                        (`compute_day_overtime`): a hard constraint is never priced away;
//   InvalidArgument      the schedule is not for this instance (a different number of scenes or
//                        days), a rule refuses an actor's days, an actor who may be released has a
//                        hold rule with a threshold (the program compares a flat hold cost, see
//                        ADR 0016), an actor with overtime terms is also paid overtime by their
//                        working rule, the matrix does not cover the instance's locations, or a
//                        line or the total does not fit in int64 (never wrapped, never clamped);
//   NotFound             an actor with a scene, or a location in use, has no pricing, a pricing is
//                        for an actor or location the instance does not have, a company move has no
//                        route.
// The whole schedule is scanned for the "has no pricing" errors: the message says how many and the
// context names the first.
//
// `constraints` is the problem's constraint set. Hard constraints are not checked here (that is the
// validator's job, and it shares no code with this); soft constraints are not scored until v0.5.
//
// Deterministic: the result depends only on the four arguments. Lines are ordered by actor index
// (working, hold, pickup), then location fees, company moves and overtime, each in the order of its
// own plan.
[[nodiscard]] Result<ScheduleCost> cost(const ProblemInstance& problem,
                                        const ConstraintSet& constraints, const Schedule& schedule,
                                        const CostProfile& profile) noexcept;

}  // namespace cuecut::engine
