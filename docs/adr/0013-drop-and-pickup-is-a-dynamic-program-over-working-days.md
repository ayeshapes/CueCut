# 0013. Drop and pickup is a dynamic program over an actor's working days; a tie is held

- **Status:** Proposed
- **Date:** 2026-11-30
- **Tickets:** M4-06

## Context

docs/specs/cost-model.md fixes the rule for one gap between two working days of an actor: release
is permitted only when `drop_and_pickup.allowed` and the gap is at least `min_release_days` long;
a permitted gap costs the lesser of its hold cost and the pickup fee, and a tie is held. M4-06
asks for this as a dynamic program over the actor's working days, with the chosen option per gap
and the breakdown lines, and adds a *re-start cost* to the release price. The spec has no re-start
cost; `Actor` and the instance JSON have no `min_release_days`; and `actor_hold` (ADR 0012) can
price held days differently from `length * rate`.

## Decision

- **`plan_drop_and_pickup`** (`drop_and_pickup.hpp`) is a pure function of one actor's working
  days, the shooting days, the policy and three `Money` amounts. It returns a plan or an
  `InvalidArgument` `Status`, never throws, and is deterministic: there is no randomness.
- **The program:** `best[0] = 0` and `best[g + 1] = best[g] + (the cheaper legal option of gap
  g)`, over the gaps in day order; the option taken at each step is recorded and read out. Gaps do
  not interact, so the result equals the sum of per-gap minima. The structure is kept because the
  ticket asks for it and because a rule that couples gaps (a limit on releases, a re-start that
  depends on the previous gap) would add state to this table and change nothing around it.
- **Both options of a gap are compared as gap costs.** Only the chosen amount is added to the
  running total, so an option that is not taken cannot overflow it. A cost that does not fit in
  int64 (the hold cost `length * rate`, `fee + re-start`, the total) is `InvalidArgument`.
- **A tie is held.** Release only when permitted and strictly cheaper. This is the spec's rule;
  the plan records the choice, because the amount is the same either way.
- **The re-start cost is part of the release price:** `release cost = pickup fee + re-start cost`,
  once per released gap, whatever its length. It is a separate `ACTOR_PICKUP_FEE` line with its own
  note (no new `CostComponent`: values 0 to 5 are stable and a new one is an API change); it is
  left out when it is 0, the pickup fee line is not, so a free release is still visible.
- **A gap counts shooting days.** The input carries the shooting days of the whole schedule; a gap
  is the shooting days strictly between two adjacent working days, and a pair with none has no gap
  (cost-model.md, decision 3). A working day that is not a shooting day is `InvalidArgument`.
- **`min_release_days` is an input field** (at least 1), not yet a field of `Actor`. So are the
  re-start cost and the three amounts: the plan does not resolve `pickup_fee_ref` or
  `rate_card_ref`.
- **Hold lines are one per shooting day** at the hold rate, as the hold rule makes them, and
  `held_days()` returns the same days for `ActorWork::days_held`.

## Alternatives considered

- **A per-gap minimum with no table.** The same numbers with less code. Not chosen: the ticket
  asks for a dynamic program, and the table is where a coupling rule would go.
- **Compare the two running totals** (`best[g] + hold` against `best[g] + release`). Same result,
  but an unchosen option's overflow would fail a plan whose chosen total fits.
- **Ties go to release.** Rejected: the spec fixes the tie as held, and the spec's tie row
  depends on it.
- **A new `CostComponent` for the re-start cost.** Rejected: it widens a stable enum and the API
  mapping for a cost that is paid for the same event as the fee.
- **Fold the re-start cost into one pickup line.** Smaller breakdown, but a reader cannot tell a
  fee from a re-start cost, and the notes exist to say what a line is.
- **Calendar days for the gap length.** Rejected by cost-model.md decision 3; the input would not
  need the shooting days, but a weekend would make a gap releasable that the contract says is not.
- **Read the shooting days from the instance.** The engine's calendar does not yet say which days
  are shot; the caller knows, so it passes them.

## Consequences

### Benefits

- Every number in the tests is a product and a sum of two or three amounts, and the program is
  checked against brute force over all hold-or-release combinations for gaps up to 8 days.
- The decision needs no change to `Actor`, the instance JSON, the registry or the evaluator.

### Trade-offs we accept

- **Two readings are unconfirmed with practitioners:** that real contracts have a minimum release
  length (cost-model.md, decision 2) and that a re-start cost is charged with the pickup fee, once
  per gap. Both change the numbers for the same schedule.
- **The hold cost is `length * rate`,** which is not the `actor_hold` rule's price once a tier or a
  contract window applies (ADR 0012, cost-model.md "Open"). Until it is priced through the rule, a
  tiered contract can be released or held on the wrong comparison. `TODO(M4-NEW)` marks the line.
- **The hold lines and the `actor_hold` rule price the same days.** A caller must use one: pay
  both and the actor is paid twice.
- **The caller assembles the input** (shooting days, the actor's working days, the amounts); no
  code builds it from a schedule and an instance yet.
