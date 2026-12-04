#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "cuecut/engine/cost_breakdown.hpp"
#include "cuecut/engine/ids.hpp"
#include "cuecut/engine/money.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/production_calendar.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"

// Overtime (docs/specs/cost-model.md, "Overtime"; ADR 0015).
//
// A shooting day has a regular length, taken from the production calendar. Minutes worked beyond it
// are overtime. Overtime is MONEY: each actor on call beyond the regular day is charged their
// hourly rate times the overtime minutes times a configured multiplier, and that charge is an
// `OVERTIME` line of a `CostBreakdown`. It is never also a penalty: nothing here produces a
// penalty, and the soft constraint `OVERTIME` must not score minutes that are priced here.
//
// Everything is integer: money is `Money` (minor units), time is whole minutes, days are `DayIdx`.
// No float, no double.

namespace cuecut::engine {

// One shooting day (a day with at least one slot) measured against the calendar's daily limit.
struct DayOvertime {
    DayIdx day;
    // The length of the day's work: from the start of its first slot to the end of its last slot,
    // in minutes, the gaps between slots included. Slot order within the day does not matter.
    std::int32_t worked_minutes;
    // The regular day: `day_capacity_minutes(day) + meal_minutes_for_day(day)`. The calendar's
    // capacity is net of meals, the span above is not, so the meals the calendar takes that day are
    // added back.
    std::int32_t limit_minutes;
    // max(0, worked_minutes - limit_minutes). Never more than the calendar's
    // `overtime_limit_minutes`.
    std::int32_t overtime_minutes;
};

// Measures every shooting day of `schedule` against `calendar`: one entry per day that has at least
// one slot, in day order. A schedule with no slot gives an empty list.
//
// ConstraintViolation, with nothing returned, when the schedule breaks a hard limit of the calendar
// instead of merely working overtime (a hard constraint is never priced away): a shooting day that
// the calendar does not work, or a day whose worked minutes exceed `limit_minutes +
// overtime_limit_minutes`. The message says how many days break a limit and the context names the
// first. A day that reaches the overtime limit exactly is allowed.
//
// Deterministic: depends only on the schedule and the calendar.
[[nodiscard]] Result<std::vector<DayOvertime>> compute_day_overtime(
    const Schedule& schedule, const ProductionCalendar& calendar) noexcept;

// How one actor is paid for overtime. A different rule for each actor is the point: the rate and
// the multiplier are the actor's own, the regular day they apply to is the calendar's.
struct ActorOvertimeTerms {
    // Index into the instance's actors. Must be valid (not negative).
    ActorIdx actor;
    // The actor's hourly rate, in minor units. Not negative. Zero is "no overtime pay" and still
    // gets its (zero) line, so the overtime is visible.
    Money hourly_rate;
    // The multiplier as a whole percentage: 150 is time and a half, 100 is straight time. At least
    // 100.
    std::int64_t multiplier_percent;
};

// One actor's overtime on one day.
struct ActorOvertime {
    DayIdx day;
    ActorIdx actor;
    // From the start of the actor's first scene of the day to the end of their last, gaps included.
    std::int32_t on_call_minutes;
    // max(0, on_call_minutes - the day's limit_minutes). Always above 0 here.
    std::int32_t overtime_minutes;
    // hourly_rate * overtime_minutes * multiplier_percent / 6000, rounded half up once.
    Money amount;
};

// The overtime of a schedule: the days, who is paid for what, the total, the lines.
struct OvertimePlan {
    // Every shooting day, as `compute_day_overtime` returns it.
    std::vector<DayOvertime> days;
    // One entry per actor and day on which the actor is on call beyond the regular day, by day and
    // then by actor index. An actor who is not in overtime has no entry.
    std::vector<ActorOvertime> actors;
    // Sum of every entry's `amount`. Zero when nobody is in overtime.
    Money total;
    // One OVERTIME line per entry of `actors`, in the same order, over the single day [d, d + 1),
    // charged to the actor (external id). The lines sum to `total`. Only OVERTIME lines: pay for
    // the regular day is the actor's working-day rule's, not this breakdown's.
    CostBreakdown breakdown;
};

// The schedule-wide evaluator (`cost`, cost_evaluator.hpp, M4-10) combines this plan with the
// actors' working pay and prices an actor's overtime exactly once: `CostProfile::create` refuses
// terms here for an actor whose working rule is `hourly` (it already pays every minute on call at
// straight time) or `hourly_overtime` (it prices overtime itself), and `cost` refuses a working
// rule that emits `OVERTIME` lines for an actor who has terms.
// TODO(M4-NEW): the terms are not read from the instance JSON yet; and the soft constraint
// `OVERTIME` must not score minutes this plan prices once the objective exists (v0.5).
//
// Prices the overtime of schedules. Read-only after creation, so one instance may be shared between
// threads.
class OvertimeCosting {
public:
    // `currency` is the currency of every plan; each term's rate must be in it.
    //
    // InvalidArgument when a term's actor index is not valid, its rate is negative or not in
    // `currency`, or its multiplier is below 100. AlreadyExists, with context naming the index,
    // when two terms are for one actor. No terms at all is valid: then any overtime is an error at
    // pricing, as below.
    [[nodiscard]] static Result<OvertimeCosting> create(
        Currency currency, std::vector<ActorOvertimeTerms> terms) noexcept;

    // Measures every day (`compute_day_overtime`), finds each actor's own overtime, and prices it.
    // An actor's on-call span is measured against the DAY's limit, so an actor who wraps before the
    // regular day ends pays nothing even when the company day runs over.
    //
    // InvalidArgument when the schedule is not for this instance (a different number of scenes or
    // of days), or when an amount, a product on the way to it or the total does not fit in int64
    // (never wrapped, never clamped). NotFound when a term's actor is not in the instance, and when
    // an actor is in overtime and has no terms (never a free overtime): the message says how many
    // actor-days cannot be priced and the context names the first. ConstraintViolation as
    // `compute_day_overtime`, before any pricing.
    //
    // Deterministic: the result depends only on the schedule, the instance and the terms.
    [[nodiscard]] Result<OvertimePlan> price(const Schedule& schedule,
                                             const ProblemInstance& instance) const noexcept;

private:
    OvertimeCosting(Currency currency, std::vector<ActorOvertimeTerms> terms)
        : currency_(currency), terms_(std::move(terms)) {}

    Currency currency_;
    // Sorted by actor index, one per actor.
    std::vector<ActorOvertimeTerms> terms_;
};

}  // namespace cuecut::engine
