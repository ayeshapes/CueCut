# 0020. Soft kinds take extra inputs through an optional context object; the two new kinds weigh 0 in the built-in profiles

- **Status:** Proposed
- **Date:** 2026-12-04
- **Tickets:** A7 (PreferredDates and ScheduleDisruption)

## Context

ADR 0017 fixed three soft kinds, each computed from a schedule and an instance alone. Two more
kinds are needed. `PreferredDates` needs the days each scene would like to be shot on, and
`ConstraintParams` carries no data for it. `ScheduleDisruption` needs a baseline schedule, which
`evaluate(schedule, instance)` does not take. Existing callers and the five built-in profiles must
keep working, and existing scores must not change. The README rules still hold: integer points
only, never money, deterministic, no exceptions across the boundary.

## Decision

- **`SoftKind` gains `PreferredDates` and `ScheduleDisruption`** (`kSoftKindCount` is 5), with the
  weights `preferred_dates` and `schedule_disruption` in `SoftWeights` and `SoftRanks`.
- **Extra inputs travel in a `SoftContext`** of two borrowed, optional pointers:
  `const PreferredDatesParams* preferred_dates` and `const Schedule* baseline`.
  `SoftConstraint::evaluate`/`describe` and `score_soft` get an overload taking the context; the
  existing two- and three-argument calls stay and pass an empty `SoftContext`.
- **`PreferredDatesParams` is the smallest new type:** one `ScenePreferredDays` (scene, half-open
  `DayRange` list) per scene that has a preference. It is not a `ConstraintParams` alternative,
  because soft kinds are built from a `SoftKind` alone.
- **`PreferredDates`:** 1 point per placed scene whose day is in none of its ranges. No entry, an
  empty list or an unplaced scene costs 0. An unknown or repeated scene is `InvalidArgument`.
  No parameters at all means 0 points.
- **`ScheduleDisruption`:** 1 point per scene placed in both the schedule and the baseline on
  different days. Time and position inside a day are not compared; an unplaced scene on either side
  counts 0. A missing baseline, or one with another scene or day count, is `InvalidArgument`:
  a missing baseline is not "no disruption".
- **The five built-in profiles keep their weights;** the new kinds weigh 0, so no existing score
  changes. `score_soft` skips weight 0 kinds, so a missing baseline matters only when the
  disruption weight is above 0.

## Alternatives considered

- **Add alternatives to `ConstraintParams`.** Rejected: `make_soft_constraint` takes a kind only
  (ADR 0017), and a baseline schedule is not a constraint parameter.
- **Store the baseline inside the constraint object (constructor argument).** Rejected: it makes
  `make_soft_constraint(kind)` stateful and breaks the one-line `score_soft` loop over kinds.
- **Treat a missing baseline as 0 points.** Rejected: it hides a caller mistake as a perfect score.

## Consequences

### Benefits

- Existing callers compile and score exactly as before.
- One context carries whatever a later kind needs without another signature change.

### Trade-offs we accept

- The context holds borrowed pointers; the caller keeps the data alive for the call.
- `PreferredDates` has no JSON source yet; the instance format does not carry preferences. Revisit
  when the schema is frozen.
