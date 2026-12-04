# 0016. The schedule cost is assembled from a pricing profile; every priced thing is counted once, as money; a complete schedule is priced or an error is returned

- **Status:** Proposed
- **Date:** 2026-12-03
- **Tickets:** M4-10

## Context

M4-10 asks for the evaluator that prices a whole schedule: actor pay, hold pay, pickups, location
fees, company moves and overtime, as a `CostBreakdown`, plus a separate preference penalty that is
never added to money. The parts exist (M4-02 to M4-09) but none builds its input from an instance
and a schedule, and several ticket notes left a question to this one: the `actor_hold` rule can
price a held gap differently from `length * rate` (ADR 0013), an actor's overtime can be priced by
two sources (ADR 0015), and the instance and its JSON carry no rates, fees, travel matrix,
overtime terms or `min_release_days`. Location fees did not exist at all.

## Decision

- **`cost(problem, constraints, schedule, profile)` returns `ScheduleCost`:** a `CostBreakdown`
  (money) and a `PenaltyTotal` (unitless points). They are separate types and are never summed. The
  penalty is empty until v0.5: nothing scores a soft constraint, and what has a price is never also
  a penalty.
- **A `CostProfile` holds the prices,** because the instance carries none. It is built once, is
  read-only, and may be shared between threads. It is not the API's scheduling profile (a named
  constraint set). It holds, per actor, a working-day config, an `actor_hold` config, the pickup
  fee, the re-start cost, `min_release_days` and optional overtime terms; the location fees; the
  stated travel matrix and the move rates (the closure is computed once, in `create`).
- **A location is paid one flat fee per shooting day on which at least one scene is shot there,**
  whatever the number or length of the scenes (`LocationFees`, `LOCATION` lines, one per location
  and day, by day then location index). A used location with no fee is `NotFound`, never free.
- **Actor pay is built from the schedule.** An actor's worked days are the days with a scene of
  theirs; the scene times are the slots' `[start, end)` sorted by start, so pay does not depend on
  the order the slots were added. The contract window comes from the actor.
- **A gap counts the shooting days of the whole schedule** (a day with at least one slot), so a
  weekend between two working days is not part of it (cost-model.md, decision 3).
- **Hold or release is the drop-and-pickup program's decision; hold days are priced by the rule.**
  The program is given the flat hold cost (`length * hold_day_rate`, or 0 when `paid` is false) and
  decides. Its held days are passed to the working-day rule and to the `actor_hold` rule through
  `ActorWork::days_held`. Of the program's lines only `ACTOR_PICKUP_FEE` is kept; its `ACTOR_HOLD`
  lines are not copied, because the hold rule prices the same days.
- **A tiered hold rule on an actor who may be released is `InvalidArgument`.** The program compares
  one flat number, and a tier would make that comparison wrong. The same rule on an actor who may
  not be released is priced by the rule, tiers included. A held day outside the actor's contract
  window costs nothing in the rule but is counted at full rate by the program; the two agree
  whenever the worked days are inside the contract, which the validator checks and this does not.
- **An actor's overtime is priced by exactly one source.** With terms (`ActorPricing::overtime`) the
  calendar prices it (`OvertimeCosting`) and the working-day rule must not: `create` refuses terms
  with `hourly` or `hourly_overtime`, and `cost` refuses a working rule that returns any `OVERTIME`
  line for an actor who has terms. Without terms the working rule must price it itself: `create`
  refuses no terms with any rule other than `hourly` or `hourly_overtime`. To measure the whole
  schedule the profile gives `OvertimeCosting` a zero-rate term for every actor without real terms,
  and `cost` keeps only the overtime lines of actors whose terms are real.
- **Hard constraints are not priced away.** In order: a schedule for another instance
  (`InvalidArgument`); a scene not placed, all named (`ConstraintViolation`); a day the calendar does
  not work or beyond its overtime limit (`ConstraintViolation`, `compute_day_overtime`); then pricing
  errors. Nothing is returned on any error. The other hard constraints are the validator's, which
  shares no code with this.
- **Pricing errors are never silent.** `NotFound` for an actor with a scene and no pricing (all
  counted, the first named), a pricing or fee for an actor or location the instance lacks, a used
  location with no fee, and a company move with no route. `InvalidArgument` for a rule that refuses
  an actor's days, a matrix that does not cover the instance's locations, and any line or the total
  that does not fit in int64 (never wrapped or clamped; a total of exactly int64 max is accepted).
- **Lines are ordered** by actor index (working, hold, pickup), then location fees, company moves
  and overtime, each in the order of its own plan, so the result is deterministic for a fixed
  input and profile (ADR 0004).
- **Everything is integer.** Money is `Money`, time is minutes plus a day index.

## Alternatives considered

- **Put rates, fees and terms on `ProblemInstance` and the instance JSON.** That changes the
  importer and the API draft, which M4-10 does not ask for. A profile keeps them an explicit input
  until a later ticket decides where they live.
- **Price a tiered hold through the rule inside the program.** That is the real fix for ADR 0013's
  open question, but it changes `plan_drop_and_pickup` (M4-06). Refusing the combination is honest
  and small; the change can follow.
- **Use the program's hold lines and skip the hold rule.** Those cannot express a tier or a
  contract window, which is why the rule exists (ADR 0012).
- **Add `overtime` handling to `OvertimeCosting` for actors without terms.** That edits M4-09 for a
  need only the evaluator has; a zero-rate term and a filter keep the change inside this ticket.
- **Count calendar days in a gap.** It would price a weekend as hold days and release actors who
  should be held.
- **Score a soft penalty for the priced components.** It would count the same minutes and moves
  twice.

## Consequences

### Benefits

- One call prices a complete schedule into lines a person can read, and every number in the tests
  is a sum of rates and counts worked by hand.
- An unpriced thing, a double-priced overtime or a hard-limit breach cannot produce a cost.
- The evaluator names no concrete payment rule except the two whose overtime behaviour it must know.

### Trade-offs we accept

- **The profile is built by hand.** Nothing reads rates, fees, terms or `min_release_days` from the
  instance yet (`TODO(M4-NEW)`).
- **The profile knows two rule types by name** (`hourly`, `hourly_overtime`) as the ones that price
  overtime themselves. A new rule that does must be added there; until then `cost` catches it by
  its lines, for an actor who has terms.
- **A tiered hold rule cannot be combined with release** until the program prices holds through the
  rule (`TODO(M4-NEW)` in `drop_and_pickup.cpp`).
- **The soft constraints are not scored** until v0.5.
- Revisit the one-flat-fee-per-day reading of location fees if practitioners say fees are per
  hour or per scene.
