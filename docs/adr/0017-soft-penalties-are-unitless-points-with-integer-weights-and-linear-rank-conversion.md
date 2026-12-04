# 0017. Soft penalties are unitless points, weighted by integers; a user's ranking becomes weights by a linear rule

- **Status:** Proposed
- **Date:** 2026-12-04
- **Tickets:** none recorded in the code (to be filled in)

## Context

A schedule is judged on two things that must not be confused: what it costs, and how well it fits
the production's preferences. ADR 0016 prices everything that has a real price (actor pay, hold,
pickups, location fees, company moves, overtime) as `Money`, and keeps a separate `PenaltyTotal`
that is never added to money. The soft constraints fill that penalty side: shooting days, location
grouping and actor idle gaps.

Three rules from the README bound the answer: money and time code uses no floating point; penalties
are unitless points and are never added to money; and a result is deterministic for a fixed input
and profile. Users also need a way to say what matters most without choosing numbers: they rank the
constraints they care about, and five named profiles exist for people who do not want to rank.

Two risks stand out. A preference that has a price, such as overtime, must not be scored as well as
priced. And weights multiplied by counts must not overflow quietly.

## Decision

- **A soft constraint reports raw, unweighted integer points** (`SoftConstraint::evaluate`,
  `std::int64_t` in `PenaltyTotal`). Points have no unit. They are never converted to money and
  never added to a `CostBreakdown`.
- **A weight is an integer.** 0 means the kind is not applied; otherwise `1..kMaxWeight`
  (1,000,000). `score_soft` computes `weighted = raw * weight` per kind with a weight above 0 and
  sums them. There is no floating point anywhere in it.
- **There are three kinds:** `ShootingDays`, `LocationGrouping`, `ActorIdleGaps`.
  **Company moves, overtime and hold days are not soft kinds.** They are priced as money by `cost()`
  (ADR 0012, 0014, 0015, 0016), and scoring them as points would count them twice. The idle-gap
  kind ignores hold days for the same reason.
- **A user's ranking becomes weights by one linear rule:** with `n` ranked constraints,
  `weight(r) = (n - r + 1) * 100`. Rank 1 is the most important; ties and gaps in the ranks are
  allowed; a rank outside `1..n` is `InvalidArgument`. The most important constraint weighs `n`
  times the least important one. A constraint that is not ranked has weight 0.
- **`n` is limited to `kMaxWeight / 100` (10,000),** so the largest weight, `n * 100`, is a valid
  weight. A conversion therefore cannot produce an invalid weight.
- **Overflow is an error.** When a weighted value would not fit in `int64`, `score_soft` returns
  `InvalidArgument`. It never wraps and never clamps.
- **Profiles are data.** A profile is a name (1 to 64 characters) and one weight per kind, with at
  least one weight above 0. The five built-in profiles (Budget Saver, Time Saver, Location
  Efficient, Cast Efficient, Balanced) are fixed values, found by exact name.
- **Scoring is deterministic and read-only.** Only placed scenes count, so partial schedules can be
  scored.

The details and worked examples are in
[soft-constraints.md](../specs/soft-constraints.md).

## Alternatives considered

- **Express penalties in money** (a price per idle hour, per extra location day). It would let one
  number rank schedules, but it invents prices nobody has stated, mixes preference with cost, and
  breaks the rule that penalties are never added to money.
- **Floating-point weights or normalised scores.** The project rule is no floating point in cost or
  time code, and results must be identical on every platform.
- **Other rank-to-weight curves** (geometric, or weights that sum to a fixed total). A linear step
  is easy to state, to check by hand and to explain to a user, and stays in integers. A curve
  would hide which constraint wins a trade-off.
- **Make users type weights directly.** Supported for custom profiles, but ranking is the main way
  a non-expert says what matters.
- **Clamp an overflowing score to the maximum.** Rejected by the project rule that nothing is
  relaxed silently: a clamped score could rank two different schedules as equal.
- **Score overtime and company moves as soft constraints too.** Rejected, as above: it counts
  priced things twice (ADR 0016).

## Consequences

### Benefits

- Cost and preference stay apart, in two types that cannot be summed by accident.
- Every score is a sum of products of integers, so a test can work it out by hand, and the
  results are the same for a fixed input and profile.
- A rank list can never yield an invalid weight, and an overflow is reported instead of hidden.

### Trade-offs we accept

- **Points from different kinds are comparable only through the weights.** One idle hour, one extra
  location day and one shooting day are each one raw point; the profile decides how much each
  matters. The built-in profiles use weights from 1 to 10, while ranked weights are multiples of
  100, so totals are only comparable under the same weights.
- **The linear rule makes equal steps between ranks.** A user who thinks rank 1 is far more
  important than rank 2 must use a custom profile.
- **Only three kinds are scored.** Preferred dates and schedule disruption have no kind yet.
- Revisit the step of 100, or the linear curve, if users report that ranked results do not match
  what they meant.
