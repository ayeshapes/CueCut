# 0012. Hold pay is a separate rule, priced per hold day from the caller's held days and the contract window

- **Status:** Proposed
- **Date:** 2026-11-30
- **Tickets:** M4-05

## Context

M4-04 priced an actor's worked days and left held days unpaid ("hold pay is a later rule").
`ActorWork` already carries `days_held`, which the caller takes from the drop-and-pickup costing
(docs/specs/cost-model.md), but it carries no contract window. M4-05 asks for a hold-day rate, a
paid or unpaid hold, and a threshold of consecutive days after which a hold pays more. It defines a
hold day as a non-working day between two working days of the same actor, inside the contract
window, and a hold outside the window is to be ignored. It does not say what "consecutive" means
when the day indices include days nothing is shot, whether the higher rate applies to the whole hold
or only to the days beyond the threshold, or where the contract window comes from. The README
forbids floating point in cost code and requires `Status` and `Result<T>` at the boundary.

## Decision

- **Hold pay is its own rule type, `actor_hold`,** registered through the M4-03 registry by its own
  function, `register_actor_hold_rules`. It prices held days only and the working-day rules skip
  them, so an actor's pay is the two breakdowns added and no day is paid twice.
- **`ActorWork` gains the contract window:** `contract_start` and `contract_stop`, each an optional
  `DayIdx`, inclusive at both ends and open when absent, exactly as `Actor` defines them. They are
  validated for every rule (valid days, stop not before start). Only the hold rule reads them. Pay
  rules do not check that worked days are inside the contract: that stays a hard constraint for the
  validator (ADR 0008).
- **A hold day is a listed held day that is strictly between the actor's first and last worked day
  and inside the contract window.** Any other held day is ignored: zero cost, not counted, not an
  error. The rule does not derive hold days from the worked days; it prices the days the caller
  lists, so the caller's release decisions (drop and pickup) are respected.
- **A run is the hold days between the same two adjacent worked days, numbered from 1,** and the
  count restarts after every worked day. It is not defined by consecutive day indices, because
  indices include days nothing is shot and the rule cannot see which. Hold days outside the contract
  are removed before numbering, so a run is counted from its first day inside the window.
- **The threshold is marginal.** With `threshold_days = N`, hold days 1 to N of a run pay
  `hold_day_rate` and day N + 1 onwards pay `threshold_day_rate`. `N` is at least 1.
  `threshold_days` and `threshold_day_rate` are both given or both absent; one alone is
  `MissingField` on the absent one. The tier rate is an absolute amount, not a multiplier, and is
  not required to exceed the base rate.
- **`paid` is an explicit required boolean, and `hold_day_rate` is required even when it is false.**
  An unpaid hold has no lines and costs zero. A paid hold at rate 0 has one zero line per hold day.
- **One `ACTOR_HOLD` line per hold day,** for the single day `[d, d + 1)`, with a note that says its
  place in the run.
- Config problems reuse the six `PaymentConfigErrorCode`s. No new code is added.

## Alternatives considered

- **Add the rule to `register_actor_payment_rules`.** One call for everything, but it changes a
  function whose documented contract is "adds the three, all or nothing" and the tests that count
  three. A separate function leaves every existing caller and test as it was.
- **Derive hold days inside the rule** (every non-worked day between the first and last worked day).
  Needs no `days_held`, but it would pay for gaps that drop-and-pickup released, and it would count
  non-shooting days. The caller already knows which gaps are held.
- **Consecutive day indices as the run.** Literal reading of "consecutive days", but one weekend
  between two shooting days would split a hold into two short runs and the threshold would rarely be
  reached. Counting the listed days in a gap makes the caller's list the single source of truth.
- **A retroactive tier** (once a hold exceeds N days, all its days pay the higher rate). Also a
  reasonable reading of "holds beyond N days pay at a higher rate". Not chosen because the example
  says "beyond N consecutive days", which points at the days beyond; it is a one-line change to the
  rule if a contract says otherwise.
- **Count hold days outside the contract towards the threshold** (price only the in-window days, but
  number from the true start of the hold). It follows a contract that counts the whole hold. Not
  chosen because the ticket says such days are not hold days at all, so they cannot be counted.
- **A tier multiplier in percent** (as the overtime rule has). It would need a division and a
  rounding rule for something that is a flat amount per day in every contract the ticket describes.
- **`paid` optional, defaulting to true; or "unpaid" meaning a rate of 0.** A default would let a
  missing field silently price a hold, which strict loading exists to prevent; folding unpaid into
  rate 0 loses the difference between "not paid" and "paid at zero" in the breakdown.
- **The contract window in the config.** The window belongs to one actor, the config to a rate card
  that many actors may share.

## Consequences

### Benefits

- Every amount is a rate chosen by position; no arithmetic, no rounding, so each test value is a
  sum of two or three products that a person checks by hand.
- The rule needs no change to the registry, the loader or the evaluator (ADR 0007's pattern), and
  the three working-day rules and their tests are unchanged.
- The contract window is now available to any later rule that depends on it, through one validated
  place.

### Trade-offs we accept

- **Two readings are not confirmed with practitioners:** that the tier is marginal, and that the days
  of a hold before the contract starts do not count. Both change the numbers for the same schedule.
  Until a practitioner confirms them they are a default, in the same sense as `min_release_days`
  in docs/specs/cost-model.md.
- **The drop-and-pickup costing in cost-model.md prices a held gap as `length * rate`,** which is
  no longer the hold rule's price for a gap with a tier or a day outside the contract. The evaluator
  is not written yet; when it is, it must price held gaps through this rule (docs/specs/cost-model.md,
  "Open: the hold cost of a gap once hold pay has tiers"). No ticket exists for that yet.
- A caller must build two configs for an actor, a working-day rule and `actor_hold`, and add the
  breakdowns. How an actor points at them (`rate_card_ref`) is a later ticket.
- A run is only as good as the held days the caller lists. If the caller omits a day that is
  contractually a hold day, the rule cannot know.
- The one-day-range helper is duplicated from actor_payment_rules.cpp (about ten lines) rather than
  shared, to keep M4-04's file out of this ticket.
