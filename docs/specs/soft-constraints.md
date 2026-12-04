# Soft constraints, weights and profiles (`soft_constraint.hpp`, `soft_profiles.hpp`)

A soft constraint is a preference. It does not make a schedule illegal; it adds **penalty points**
to it. This spec describes the five built-in kinds, how raw points become weighted points, how a
user's ranking becomes weights, and the five built-in profiles. The decision behind the numbers is
[ADR 0017](../adr/0017-soft-penalties-are-unitless-points-with-integer-weights-and-linear-rank-conversion.md);
the two kinds that need extra input, and the `SoftContext` that carries it, are
[ADR 0020](../adr/0020-soft-kinds-take-extra-inputs-through-a-context-object-and-the-new-kinds-weigh-zero-in-the-builtin-profiles.md).

Hard constraints are a different thing (`hard_constraint.hpp`, see
[constraints.md](constraints.md)). A soft constraint never rejects a schedule, and a hard
constraint never scores one.

## Points are not money

Penalties are **unitless integer points** (`PenaltyTotal`, from `cost_evaluator.hpp`). They are
returned and stored apart from the monetary breakdown and are never added to it
([ADR 0016](../adr/0016-the-schedule-cost-is-assembled-from-a-pricing-profile-and-every-priced-thing-is-counted-once.md),
[cost-model.md](cost-model.md)).

**Company moves, overtime and hold days are priced as money and are NOT soft kinds.** `cost()`
prices them as `CostBreakdown` lines (ADR 0014, 0015, 0012), and scoring the same moves, minutes or
days as points would count them twice. There is no `SoftKind` for any of them. In particular the
idle-gap kind ignores hold days (below). `ConstraintType::CompanyMoves` and
`ConstraintType::Overtime` exist as soft-only constraint types in [constraints.md](constraints.md),
but nothing here evaluates them.

## The five kinds

`SoftKind` has five values, in this order (the order of `SoftScore::lines`, and the values
`0..kSoftKindCount-1`):

| Kind | Name (`soft_kind_name`) | Raw penalty | Matching `ConstraintType` |
|------|-------------------------|-------------|---------------------------|
| `ShootingDays` | `SHOOTING_DAYS` | 1 point per shooting day that has at least one scene | none (`nullopt`) |
| `LocationGrouping` | `LOCATION_GROUPING` | 1 point per extra day a location is used beyond its first, summed over locations | `LocationGrouping` |
| `ActorIdleGaps` | `ACTOR_IDLE_GAPS` | 1 point per started hour an actor waits between two calls on one day | `ActorIdleTime` |
| `PreferredDates` | `PREFERRED_DATES` | 1 point per placed scene shot on a day outside its preferred days | `PreferredDates` |
| `ScheduleDisruption` | `SCHEDULE_DISRUPTION` | 1 point per scene placed on another day than in a baseline schedule | `ScheduleDisruption` |

`soft_kind_name` returns `"UNKNOWN"` for a value outside the enum. `make_soft_constraint(kind)`
returns the built-in constraint of that kind, or `nullptr` for a value outside the enum.
`soft_kind_constraint_type(kind)` is `nullopt` for `ShootingDays`, because the proposal's 5.2 list
has no type for it.

### The interface

| Call | Meaning |
|------|---------|
| `kind()` | which `SoftKind` this is |
| `evaluate(schedule, instance, context)` | the **raw**, unweighted penalty (`PenaltyTotal`, `>= 0`) |
| `evaluate(schedule, instance)` | the same with an empty `SoftContext`; the three original kinds are unchanged, `PreferredDates` is 0 and `ScheduleDisruption` is `InvalidArgument` |
| `describe(schedule, instance, context)` / `describe(schedule, instance)` | the violations in plain language, one per line, days numbered **from 1**; empty when the penalty is 0; when the schedule cannot be evaluated, the error text |

Rules for every kind:

1. **Raw.** `evaluate` never applies a weight. Weights are applied by `score_soft` (below).
2. **Only placed scenes count.** A partial schedule can be evaluated; an empty schedule scores 0.
3. **Strict shape.** A schedule with a different scene count or day count than the instance is
   `InvalidArgument`.
4. **Deterministic and read-only.** No randomness, no change to the schedule or instance.
5. **No exceptions** cross the boundary (`Result`, `noexcept`).

### Shooting days

One point for each day that has at least one scene. Empty days between shooting days are not
counted.

### Location grouping

For each location, count the distinct days on which it is used; each day beyond the first is one
point. A location used on one day costs nothing.

### Actor idle gaps

For each actor and each day, take the actor's calls (the scenes of theirs on that day) in order of
**start time**, not slot position. The wait between one call and the next is rounded **up** to whole
hours, and each started hour is one point.

- A gap is the time between the end of one call and the start of the next. Overlapping calls and a
  call inside another make no gap.
- Days off between two work days are not scored. An actor who works on day 0 and day 3 has no idle
  gap from that. Those days are held or released and priced by `cost()` (ADR 0012, 0013), never
  scored here.

### Inputs beyond the schedule: `SoftContext`

Two kinds need data that is neither the schedule nor the instance. It travels in a `SoftContext`
(`soft_constraint.hpp`), two borrowed, optional pointers that must outlive the call:

```cpp
struct SoftContext {
    const PreferredDatesParams* preferred_dates = nullptr;  // PreferredDates reads it
    const Schedule* baseline = nullptr;                     // ScheduleDisruption compares with it
};
```

`evaluate`, `describe` and `score_soft` each have an overload that takes the context. The calls
without one pass an empty `SoftContext{}`, so **no existing caller changes** (ADR 0020).

### Preferred dates

**Data source.** `ConstraintParams` carries nothing for `PreferredDates`, so the smallest new type
was added: `PreferredDatesParams`, a list of `ScenePreferredDays { SceneIdx scene; std::vector<DayRange>
days; }`, one entry per scene that has a preference, in any order. Ranges are project-relative
`DayRange`s and half open (`range(0, 2)` is days 0 and 1). It is passed through
`SoftContext::preferred_dates`; it is not a `ConstraintParams` alternative, because a soft kind is
built from a `SoftKind` alone.

**Penalty.** 1 point for each **placed** scene whose day is in none of its ranges.

- A scene with no entry, or an entry with an empty day list, has no preference and costs 0.
- An unplaced scene costs 0.
- No `preferred_dates` in the context at all means nobody has a preference: 0 points, not an error.
- An entry naming a scene that is not in the instance (including a negative index), or two entries
  for one scene, is `InvalidArgument`. Two entries would have to be merged or ranked, and neither is
  guessed.
- Only the day is compared; the time inside the day is not.

### Schedule disruption

**Data source.** A baseline `Schedule` in `SoftContext::baseline`.

**Penalty.** 1 point for each scene that is placed in **both** the schedule and the baseline, on
**different days**.

- A scene unplaced in the schedule, or unplaced in the baseline, counts 0.
- The same day at another time or position is not disruption.
- No baseline in the context is `InvalidArgument`: a missing baseline is not "no disruption", and
  counting it as 0 would hide a caller mistake as a perfect score.
- A baseline with another scene count or day count than the instance is `InvalidArgument`.

### Worked examples for the two new kinds

Same fixture as below (4 days, scenes `S0`..`S3`), with these preferences: `S0` prefers day 0, `S1`
prefers days 0 and 1 (`range(0, 2)`), `S2` prefers day 3, `S3` states nothing. A third schedule Z
puts `S0` and `S1` on day 2 and `S2` and `S3` on day 3. The baseline is X.

| Schedule | Preferred dates | Why | Schedule disruption (baseline X) | Why |
|----------|----------------:|-----|---------------------------------:|-----|
| X | 1 | `S2` is on day 1 and prefers day 3; `S3` has no preference | 0 | the baseline itself |
| Y | 1 | `S2` is on day 1 again | 1 | only `S3` moved (day 1 to day 0); `S1` changed time, not day |
| Z | 2 | `S0` on day 2 (prefers 0), `S1` on day 2 (prefers 0..1); `S2` on day 3 is fine | 4 | `S0` 0 to 2, `S1` 0 to 2, `S2` 1 to 3, `S3` 1 to 3 |

Boundaries (`BoundariesOfAHalfOpenRange`): `S1` on day 1 costs 0 (last day of `range(0, 2)`), `S1`
on day 2 costs 1 (first day outside). Against a baseline that has only `S0` (day 0) and `S1`:
Z costs 2 (`S2` and `S3` are not in the baseline), and a schedule that has only `S0` on day 3
costs 1.

Scored: Z with weights `{0, 0, 0, 3, 5}` is 2\*3 + 4\*5 = 6 + 20 = 26. Y with weights `{1, 2, 3, 4, 5}`
has raw 2 / 0 / 0 / 1 / 1 and totals 2 + 0 + 0 + 4 + 5 = 11, one line per kind in `SoftKind` order.

### Worked examples (from `tests/engine/soft_constraint_test.cpp`)

The fixture: 4 days (a plain Monday-to-Friday 08:00-16:00 week), locations `LOC0` and `LOC1`,
actors `A0` and `A1`, and four one-hour scenes:

| Scene | Location | Actors |
|-------|----------|--------|
| `S0` | `LOC0` | `A0` |
| `S1` | `LOC0` | `A0`, `A1` |
| `S2` | `LOC1` | `A1` |
| `S3` | `LOC0` | `A0` |

Times are minutes since midnight (480 = 08:00).

| Schedule | Placements | Shooting days | Location grouping | Idle gaps |
|----------|------------|---------------|-------------------|-----------|
| X | day 0: `S0` 480-540, `S1` 720-780; day 1: `S2` 480-540, `S3` 600-660 | 2 | 1 | 3 |
| Y | day 0: `S0` 480-540, `S1` 540-600, `S3` 600-660; day 1: `S2` 480-540 | 2 | 0 | 0 |

Why X scores what it does:

- Shooting days: days 0 and 1 have scenes, so 2.
- Location grouping: `LOC0` is used on days 0 and 1, which is 2 days, so 1 extra. `LOC1` is used on
  day 1 only, so 0.
- Idle gaps: `A0` on day 0 waits from 540 to 720, which is 180 minutes, which is 3 hours. `A1` is
  alone each day.

More cases from the same tests:

| Case | Result |
|------|--------|
| no scenes placed | shooting days 0 |
| scenes on days 0 and 3 only | shooting days 2 |
| `S0` day 0, `S1` day 2, `S3` day 3, all `LOC0` | location grouping 2 (3 days, 2 extra) |
| `A0` waits 590 - 540 = 50 minutes | idle gaps 1 (one started hour) |
| `A0` waits 601 - 540 = 61 minutes | idle gaps 2 (two started hours) |
| `A0`: `S0` 480-720, `S1` 500-560 (inside), `S3` 700-760 (starts before `S0` ends) | idle gaps 0 |
| `A0` works day 0 and day 3 only | idle gaps 0 |
| slots listed `S1` (720) before `S0` (480) on one day | idle gaps 3 (sorted by start time) |

### What `describe` says

For schedule X the output contains, among other things:

- location grouping: the location's external id and `2 different days` (`LOC0`);
- idle gaps: the actor (`A0`), `180 minute` and `shooting day 1` (day index 0, numbered from 1);
- shooting days: `2 shooting day`.

For schedule Y, `describe` of location grouping and of idle gaps is empty.

Day numbering differs from the hard constraints: `describe` numbers days from 1, while hard
constraint `explain` names days by day index (constraints.md).

## Raw versus weighted points

| | Raw | Weighted |
|---|-----|----------|
| What | the count a kind reports | `raw * weight` |
| Produced by | `SoftConstraint::evaluate` | `score_soft` |
| Stored in | `SoftPenaltyLine::raw` | `SoftPenaltyLine::weighted`, summed into `SoftScore::total` |
| Type | `std::int64_t` points | `std::int64_t` points |

Both are points. Weighted points are not money and are not added to a `CostBreakdown`.

## Ranks to weights

The user ranks the `n` soft constraints they care about; rank 1 is the most important. A weight is
derived by a linear formula, in integers only:

```
weight(r) = (n - r + 1) * kRankWeightStep        kRankWeightStep = 100
```

`ranks_to_weights(ranks)` takes one rank per constraint and returns one weight per rank, in the same
order.

Rules:

- Every rank must be in `1..n`, where `n` is the number of ranks given.
- **Ties are allowed**, and so are **gaps** (`1, 1, 3` is valid; `3, 1, 2` is valid in any order).
- The most important constraint weighs `n` times the least important one.
- The largest weight is `n * 100`, so `n` is limited to
  `kMaxRankedConstraints = kMaxWeight / kRankWeightStep`. With `kMaxWeight = 1,000,000`
  (`constraint.hpp`) that is 10,000, and the largest possible result, `n = 10,000` at rank 1, is
  exactly `kMaxWeight`. Every result is therefore a valid soft weight.
- An empty list gives an empty list of weights.
- A rank outside `1..n`, or `n` above the limit, is `InvalidArgument`.

Worked examples (from `RankWeightTest`):

| Ranks | n | Weights | Why |
|-------|---|---------|-----|
| `1, 2, 3` | 3 | `300, 200, 100` | (3-1+1)\*100, (3-2+1)\*100, (3-3+1)\*100 |
| `3, 1, 2` | 3 | `100, 300, 200` | same formula, ranks in another order |
| `1, 1, 3` | 3 | `300, 300, 100` | a tie at rank 1; rank 2 is unused |
| `1` | 1 | `100` | (1-1+1)\*100 |
| *(empty)* | 0 | *(empty)* | |
| `0, 1` | 2 | error | rank 0 is below 1 |
| `1, 3` | 2 | error | rank 3 is above n = 2 |
| `-1` | 1 | error | negative rank |
| `2` | 1 | error | rank 2 is above n = 1 (`InvalidArgument`) |

### `weights_from_ranks`

`SoftRanks` holds an optional rank per kind (`shooting_days`, `location_grouping`,
`actor_idle_gaps`, `preferred_dates`, `schedule_disruption`); an empty optional means not ranked. `weights_from_ranks(ranks)` sets `n` to the
number of ranked kinds, converts with `ranks_to_weights`, and gives every unranked kind weight 0
(**a constraint that is not ranked is not applied**).

| Input | Result |
|-------|--------|
| `shooting_days = 1`, `actor_idle_gaps = 2` | `SoftWeights{200, 0, 100}` (n = 2: rank 1 gives 200, rank 2 gives 100) |
| nothing ranked | `InvalidArgument` |
| only `location_grouping = 2` | `InvalidArgument` (n = 1, rank 2 is out of range) |
| `shooting_days = 1`, `preferred_dates = 2`, `schedule_disruption = 3` | `SoftWeights{300, 0, 0, 200, 100}` |

## Weights and profiles

`SoftWeights` holds one integer weight per kind, in `SoftKind` order: `shooting_days`,
`location_grouping`, `actor_idle_gaps`, `preferred_dates`, `schedule_disruption`. **0 means the kind
is not applied**; otherwise the weight is `1..kMaxWeight`. `weight_of(kind)` looks one up. Two
`SoftWeights` compare equal when all five weights are equal.

`SoftProfile` is a name plus a `SoftWeights`. A custom profile is just one of these.

`validate_profile(profile)` returns `InvalidArgument` when:

- the name is empty or longer than `kMaxProfileNameLength` (64) characters,
- a weight is outside `0..kMaxWeight`, or
- no weight is above 0.

From `SoftProfileTest`: `{"Mine", {0, 0, 7}}` and `{"Max", {kMaxWeight, 0, 0}}` are valid (the two
new weights default to 0); `{"Only disruption", {0, 0, 0, 0, kMaxWeight}}` is valid; an empty
name, all-zero weights, a negative weight, a weight of `kMaxWeight + 1` and a 65-character name are not.

### The five built-in profiles

`builtin_profiles()` returns these five, in this order, as data. All five pass `validate_profile`.

| Profile | Shooting days | Location grouping | Actor idle gaps | Preferred dates | Schedule disruption |
|---------|--------------:|------------------:|----------------:|----------------:|--------------------:|
| Budget Saver | 6 | 3 | 6 | 0 | 0 |
| Time Saver | 10 | 2 | 1 | 0 | 0 |
| Location Efficient | 2 | 10 | 1 | 0 | 0 |
| Cast Efficient | 2 | 1 | 10 | 0 | 0 |
| Balanced | 5 | 5 | 5 | 0 | 0 |

The two new kinds weigh 0 in all five profiles, so **no existing score changes**. A caller who
wants them builds a custom `SoftProfile`/`SoftWeights` (or ranks them with `weights_from_ranks`).
`BuiltInProfilesScoreTheSameWithoutAContext` pins schedule X to 33, 25, 17, 35 and 30 for the five
profiles, in order.
`find_builtin_profile(name)` returns the profile with exactly that name, or `nullptr`. The match is
exact and case-sensitive (`"balanced"` finds nothing).

The built-in weights are small numbers (1 to 10); weights from `ranks_to_weights` are multiples of
100. A weight only has meaning next to the other weights of the same profile.

## Scoring

```
score_soft(weights, schedule, instance)          -> Result<SoftScore>
score_soft(weights, schedule, instance, context) -> Result<SoftScore>
```

`score_soft` evaluates every kind whose weight is above 0 and weights it. The first call is the
second with an empty `SoftContext`; the context goes to every kind. Because a kind with weight 0
is not evaluated, a missing baseline is an error only when `schedule_disruption` is above 0.

- `SoftScore::lines` has one `SoftPenaltyLine` per kind with a weight above 0, **in `SoftKind`
  order**. A line holds the `kind`, the `raw` points, the `weight` and `weighted = raw * weight`.
- `SoftScore::total` is the sum of the weighted lines (a `PenaltyTotal`).
- A kind with weight 0 has no line. All-zero weights give no lines and a total of 0, not an error.
  (A profile with all-zero weights is refused by `validate_profile`; `score_soft` does not take a
  profile.)

Worked examples (from `SoftScoreTest`), with schedule X (raw 2 / 1 / 3) and Y (raw 2 / 0 / 0):

| Schedule | Weights | Calculation | Total |
|----------|---------|-------------|------:|
| X | Balanced 5/5/5 | 2\*5 + 1\*5 + 3\*5 = 10 + 5 + 15 | 30 |
| X | Time Saver 10/2/1 | 2\*10 + 1\*2 + 3\*1 = 20 + 2 + 3 | 25 |
| X | Cast Efficient 2/1/10 | 2\*2 + 1\*1 + 3\*10 = 4 + 1 + 30 | 35 |
| Y | Balanced 5/5/5 | 2\*5 + 0\*5 + 0\*5 | 10 |
| X | `{0, 0, 4}` | 3\*4 (one line, `ActorIdleGaps`, weighted 12) | 12 |
| X | `{0, 0, 0}` | no lines | 0 |

For Balanced on X the lines are `raw` 2, 1, 3, and the idle-gap line has `weighted` 15. The same input
always gives the same output.

### Overflow

`score_soft` never wraps and never clamps; this holds for all five kinds, since every kind goes
through the same checked multiply and checked sum. When a weighted value would not fit in `int64`,
it returns `InvalidArgument`. (The two new kinds count at most one point per scene, so their raw
value cannot overflow; the weighted product and the total are still checked.) The same code is returned for a weight outside `0..kMaxWeight`
(including `-1` and `kMaxWeight + 1`) and for a schedule that is not for the instance (another day
or scene count).

## Errors

| Call | Situation | Code |
|------|-----------|------|
| `evaluate` | schedule has another scene or day count than the instance | `InvalidArgument` |
| `evaluate` (`PreferredDates`) | an entry names a scene outside the instance, or two entries name one scene | `InvalidArgument` |
| `evaluate` (`ScheduleDisruption`) | no baseline, or a baseline with another scene or day count | `InvalidArgument` |
| `ranks_to_weights` | a rank outside `1..n`, or `n` above `kMaxRankedConstraints` | `InvalidArgument` |
| `weights_from_ranks` | nothing ranked, or an invalid rank | `InvalidArgument` |
| `validate_profile` | empty or over-long name, weight outside `0..kMaxWeight`, no weight above 0 | `InvalidArgument` |
| `score_soft` | weight outside `0..kMaxWeight`, schedule not for the instance, weighted value overflows `int64`, or any error of a weighted kind (for example no baseline with a disruption weight above 0) | `InvalidArgument` |

## Choices to know about

1. **Five kinds only.** The soft constraint types priced as money (company moves, overtime, hold
   days) have no `SoftKind` and are not scored.
2. **The constraint's parameters are not consulted.** `make_soft_constraint` takes a kind only, so
   the `count_hold_days` and `count_idle_hours` parameters of `ActorIdleTime` do not change what
   `ActorIdleGaps` scores. Hold days are never scored. The extra data of the two new kinds comes
   from `SoftContext`, not from `ConstraintParams`.
   **`PreferredDates` has no JSON source yet:** the instance format carries no preferred days, so
   a caller builds `PreferredDatesParams` in code until the schema is frozen.
3. **The scores are not part of the cost.** `cost()` and `score_soft` are separate calls with
   separate result types. Nothing here combines them.
4. **Not checked for legality.** A soft score says nothing about whether the schedule satisfies the
   hard constraints; that is the validator's job
   ([validator.md](validator.md), ADR 0008).

Tests: `tests/engine/soft_constraint_test.cpp`.
