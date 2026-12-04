# 0015. Overtime is priced per actor and day from the actor's own span beyond the calendar's regular day, as money only; a day past the calendar's limit is an error, not a price

- **Status:** Proposed
- **Date:** 2026-12-02
- **Tickets:** M4-09

## Context

M4-09 asks for overtime minutes per day from the calendar's daily hour limits (M1-07) and the
overtime cost per actor under a configured multiplier. Overtime is part of monetary cost and must
not be counted again as a penalty. The ticket leaves open what "the limit" is when the calendar's
capacity is net of meals, whose minutes are measured (the company's or each actor's), what happens
to a day beyond what the calendar allows at all, where the rate and the multiplier come from, and
how this avoids paying the same minutes twice: the `hourly_overtime` actor rule (M4-04) already
emits `OVERTIME` lines, and the soft constraint `OVERTIME` (constraints.md) is a penalty.
`ProblemInstance` and the instance JSON carry no overtime terms, and no schedule-wide cost
evaluator exists yet.

## Decision

- **A shooting day is a day with at least one slot.** Its worked minutes are the span from the
  start of its first slot to the end of its last, gaps and meals included. Slot order does not
  matter.
- **The regular day is `day_capacity_minutes(day) + meal_minutes_for_day(day)`.** The calendar's
  capacity is net of meals; the span is not (the schedule has no meal slot, so the meal is a gap
  inside the day), so the meals taken that day are added back. A `max_daily_working_minutes` cap
  shortens the regular day because it shortens the capacity.
- **Day overtime is `max(0, worked - regular)`.** A day exactly at the regular length has none.
- **A day beyond the calendar's limit is `ConstraintViolation`, never a price.** That is a shooting
  day the calendar does not work, or one whose overtime exceeds `overtime_limit_minutes`. Reaching
  the limit exactly is allowed. All days are scanned; the message gives how many break a limit and
  the context names the first. Nothing is returned. A hard constraint is not relaxed by paying for
  it.
- **An actor's overtime is measured from the actor's own span:** the first start to the last end
  over the scenes they are in that day, gaps included, against the **day's** regular length. An
  actor who wraps before the regular day ends pays nothing even when the company day runs over;
  a day can run over with no actor in overtime (and then costs nothing).
- **Price is per hour, with a whole-percentage multiplier:**
  `amount = rate_per_hour * overtime_minutes * multiplier_percent / 6000`, rounded half up **once
  per actor and day** (`multiply`, `multiply`, then `divide(..., 6000, HalfUp)`). 6000 is 60
  minutes times 100 percent. This is the formula and the rounding of the `hourly_overtime` rule
  (ADR 0011), repeated here because that rule's helper is private to its file.
- **The rate and the multiplier are per actor** (`ActorOvertimeTerms`), the regular day is the
  calendar's. The multiplier is at least 100; a rate may be 0 and still gets its (zero) line.
  Terms are the caller's input to `OvertimeCosting::create`; nothing is added to `ProblemInstance`
  or to the instance JSON.
- **No terms for an actor in overtime is `NotFound`, never a free overtime.** The whole schedule is
  scanned; the message gives how many actor-days cannot be priced and the context names the first.
  An actor who is not in overtime needs no terms.
- **Bad input is `InvalidArgument`:** a negative rate, a rate in another currency, a multiplier
  below 100, an invalid actor index, a schedule with a different number of scenes or days than the
  instance, and any product or total that does not fit in int64 (never wrapped or clamped).
  `AlreadyExists` for two terms for one actor. `NotFound` also for a term whose actor the
  instance does not have.
- **The result is money only.** `OvertimePlan` holds the days, one `ActorOvertime` per actor and
  day in overtime (by day, then actor index), the total, and a `CostBreakdown` with one
  `OVERTIME` line per entry over `[d, d + 1)`, charged to the actor's external id. Nothing here
  produces a penalty.
- **Overtime is counted once.** Pay for the regular day is the working-day rule's. An actor who has
  terms here must have a `flat_daily` working-day rule: `hourly` already pays every minute on call
  at straight time, and `hourly_overtime` prices overtime itself, so either would pay the same
  minutes twice. The soft constraint `OVERTIME` must not score minutes this plan prices. Neither
  is enforced yet, because no evaluator combines the parts (`TODO(M4-NEW)` in the header).

## Alternatives considered

- **Measure the company day only and bill every actor on call for it.** Simpler, but an actor who
  wrapped at noon would be paid overtime for a day that ran late without them.
- **Measure each actor against their own contracted hours.** The ticket says the calendar's daily
  limits, and an actor's overtime threshold is already the `hourly_overtime` rule's job. One
  regular day per calendar day keeps the two meanings of "overtime" apart.
- **Use the calendar's capacity as the limit, without adding the meals back.** A perfectly regular
  day that spans a one-hour lunch would show an hour of overtime.
- **Price a day beyond `overtime_limit_minutes` anyway.** That turns a hard limit into a cost, which
  the rules forbid ("hard constraints are never relaxed silently").
- **Treat a missing term as zero.** Free overtime is the quietest way to under-cost a schedule; a
  named error is cheaper to fix.
- **Read the terms from the actor's payment rule.** The `hourly_overtime` rule's config is the one
  place that has a rate and a multiplier today, but reading it couples two rules that are meant
  to be exclusive for one actor. The terms stay an explicit input until the evaluator exists.
- **Add `overtime` fields to `Actor` or to the instance JSON.** That changes the importer and the
  API draft, which M4-09 does not ask for.
- **A penalty per overtime minute in the same function.** Overtime is money (cost-model.md, money
  is never mixed with penalties); a second price for the same minutes would count it twice.

## Consequences

### Benefits

- Every number in the tests is a product of a rate, minutes and a percentage, worked by hand.
- Overtime is a line of the same `CostBreakdown` type as every other money component, so it adds
  to the actor's other lines and is in the total once.
- A schedule past the calendar's limits cannot get a price, and an unpriced overtime cannot be
  free.

### Trade-offs we accept

- **Several readings are unconfirmed with practitioners:** that an actor's overtime is measured
  against the calendar's day, not their contract; that the span includes gaps and meals; and that
  the multiplier applies to the whole overtime at one percentage (no tiers, such as time and a
  half and then double time).
- **Rounding is per actor and day,** so a total can differ by a few minor units from rounding once
  over the whole schedule.
- **The caller assembles the terms,** and nothing yet checks that an actor with terms here is on
  `flat_daily`; a mistake there double-pays until the evaluator exists.
- **Night shoots and days crossing midnight are out of scope** (domain-model.md); a day is at most
  1,440 minutes.
- **Revisit** when overtime gains tiers, or when the instance JSON gets overtime terms: the
  multiplier would then be a schedule of percentages and the formula a sum over bands.
