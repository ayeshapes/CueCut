# 0011. Actor day pay is priced from on-call minutes, rounded half up once per amount

- **Status:** Proposed
- **Date:** 2026-11-30
- **Tickets:** M4-04

## Context

M4-03 gave payment rules a registry and a config loader, but no rule that prices anything, and
`ActorWork` carried only day indices. M4-04 needs a flat daily rate, an hourly rate with a minimum
call, and an overtime multiplier above a daily threshold, with the hours taken from the schedule's
scene start and end times. The README forbids floating point in cost code, so the step from
hours to minor units needs a stated rounding rule. A day holds one scene or several, with
gaps between them, and the ticket does not say which stretch counts as the hours worked.

## Decision

- **Hours worked on a day are the on-call span:** from the start of the day's first scene to the
  end of its last, in whole minutes, gaps between scenes included. The actor is held on set
  between scenes; paying only the scene lengths would pay nothing for the lunch break of a
  ten-hour day.
- **`ActorWork` gains `scene_times`**, the `Slot` start and end minutes of the actor's scenes per
  worked day. It is optional. Rules that pay by the hour refuse (`InvalidArgument`) a worked day
  without an entry; they never guess hours. When it is given it is validated for every rule.
- **Pay is by the minute, pro rata:** `rate * minutes / 60`. The product is computed exactly with
  checked multiplication, then divided once with `RoundingMode::HalfUp` (`money.hpp`). Overtime is
  `rate * minutes * percent / 6000`, again one division. Each amount is rounded on its own, per
  day, and the rounded amounts are added; no total is rounded.
- **The multiplier is an integer percentage** (150 is time and a half) and is at least 100. Hours
  in a config (`min_call_hours`, `overtime_threshold_hours`) are whole hours from 0 to 24.
- **Three rule types** are registered through the M4-03 registry by
  `register_actor_payment_rules`, all or nothing: `flat_daily`, `hourly`, `hourly_overtime`.
  The two hourly rules share one pricing function; `hourly` is `hourly_overtime` with a threshold
  no day can reach.
- **Overtime is its own line** with `CostComponent::Overtime`, beside the day's `ActorWorking`
  line, so the breakdown shows what the extra hours cost.
- **Overtime only counts minutes above the threshold:** a day exactly at the threshold has none.
  The minimum call must not exceed the threshold, so the straight-time minutes are
  `max(min(span, threshold), min_call)`.
- **These rules do not price held days.** Hold pay is a later rule.
- Config problems use the existing `PaymentConfigErrorCode`s; a bad range is `InvalidValue`. No new
  code is added.

## Alternatives considered

- **Sum of scene durations as the hours.** Simple and needs no gaps, but pays an actor nothing for
  waiting between scenes, which is the usual reason a minimum call and overtime exist.
- **Round up to the next hour or half hour.** Common in some agreements, but it is a contract
  term, not a default; a rule with that term can be added through the registry later.
- **Round the day's total, or the whole actor's total, once.** Fewer rounding steps, but a line
  would no longer equal its own formula, and a breakdown could not be checked line by line.
- **Overtime as a field of the hourly rule.** One fewer type, but `hourly` would then carry
  optional fields that change what it means; strict loading is clearer with one schema per type.
- **A day-rate-based overtime** (hourly equivalent of a flat day). Not asked for; it can be added
  as a fourth rule without touching these.
- **Float hours (`8.5`).** Rejected by project rule; minutes are integers (ADR 0002).

## Consequences

### Benefits

- Every amount is exact integer arithmetic with one documented rounding step; each test value can
  be checked by hand.
- A schedule that moves a scene to run later in the day changes the pay in a way a person can
  explain from the breakdown.
- The rules need no change to the registry, the loader or the evaluator (ADR 0007's pattern).

### Trade-offs we accept

- A day with a long gap between two scenes is paid for the gap; if a production's agreement says
  otherwise, that is a new rule type.
- Rounding per day can differ from rounding a weekly total by a few minor units.
- `ActorWork` must be built by a caller from the schedule (its slots and the scene's actors) and
  that assembly is not part of this decision. Until it exists, only tests build `scene_times`.
- Whether the minimum call applies to a day that is only partly worked (a start-work day, a
  travel day) is not modelled; each worked day gets the minimum.
