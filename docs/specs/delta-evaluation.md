# Delta evaluation (`delta_evaluator.hpp`)

The cost and soft-penalty change of a `Move` without pricing the whole schedule again. Every
optimizer asks this question thousands of times, so it is the performance core of the engine.

The contract is exact equality, not approximation: for every move, every cost component and the
soft total,

```
delta(move) = full(schedule after) - full(schedule before)
```

where `full` is `cost` (cost-model.md, ADR 0016) and `score_soft` (soft-constraints.md). Money and
penalty points are priced side by side and never added (ADR 0016).

## Interface

| Call | Does | State |
|------|------|-------|
| `DeltaEvaluator::create(problem, constraints, profile, weights, context, schedule)` | Prices a COMPLETE schedule once and builds the caches. Borrows `problem`, `constraints`, `profile` and the pointers in `context`; they must outlive the evaluator. `weights` and the schedule are copied | built |
| `evaluate(move)` | The `Delta`: change per `CostComponent`, their sum, and the soft change per weighted kind and in total | unchanged (observably) |
| `commit(move)` | `evaluate`, then applies the move and updates every cache and total; returns the delta applied. All-or-nothing | changed, one undo level added |
| `undo()` | Takes back the last commit that is not yet undone: schedule, caches and totals exactly as before it | restored |
| `undo_depth()` | How many commits `undo` can still take back | read |
| `schedule()`, `total_of(c)`, `total()`, `raw_points(kind)`, `penalty()` | The current schedule, totals per component and in all, raw soft points per kind, weighted soft total | read |
| `check_consistency()` | Prices the current schedule from scratch and compares every cache and total. OK, or `Internal` naming the first difference. Costs a full evaluation: for tests and debugging | read |
| `operator==` | Same schedule, same caches, same totals, same undo depth | read |

`Delta` holds `Money` per component (`of(component)`), `total`, and `soft`: one `SoftDeltaLine`
(`kind`, `weight`, `raw_delta`, `weighted_delta`) per kind whose weight is above 0, in `SoftKind`
order, plus the weighted total in `soft.total.points`. A kind with weight 0 has no line and no
cache (`raw_points` is 0).

`create` fails as `cost` does for a schedule it cannot price: `ConstraintViolation` for a scene not
placed or a day the calendar breaks, `InvalidArgument` for a schedule of another instance, and so
on. `weights` and `context` follow `score_soft` (a weighted `ScheduleDisruption` needs a baseline,
else `InvalidArgument`).

## What is cached

| Cache | Content | Recomputed when a move |
|-------|---------|------------------------|
| per day | location fees, company moves, overtime of the day; soft points of the day; locations used | touches the day (one or two days, `affected_days`) |
| per actor | days worked with their scene times; pay, hold and pickup amounts (the hold and drop-and-pickup program, ADR 0013, is per actor) | moves a scene the actor plays in |
| per location | number of days it is used (`LocationGrouping`) | changes whether the location is used on an affected day |
| shooting days | sorted list of days with at least one scene (a gap counts shooting days, ADR 0013) | empties a day or fills an empty one |
| totals | per component, their sum, raw soft points per kind, weighted soft total | always, by the move's delta |

Only the days in `affected_days` are priced again, and only the actors **of the scenes the move
names**: a move inside one day changes no actor's times, but pricing those actors anyway keeps the
rule simple and costs a few actors. An actor who is not in a moved scene is never touched.

## How `evaluate` works

`evaluate` is not `const`. It applies the move to the evaluator's **own** copy of the schedule
(`apply_move`), prices the affected days and actors from it, then applies the returned inverse move
to take it back. Reasons:

- one definition of what a move does (`schedule_move.hpp`), not a second implementation that could
  drift from it;
- the day and actor pricing read slots from a `Schedule`, so a scratch schedule is the natural input;
- the inverse move is exact (schedule-moves.md), so the evaluator is observably unchanged.

The price is that even a "read" needs exclusive access: **an evaluator is not thread-safe**. Use one
per thread; copying an evaluator gives an independent one (the tests rely on it).

## Legality

An illegal move is still priced. Time order, overlap, actor availability, locks and the hard
constraints are the caller's check, reported apart from any cost (schedule-moves.md). Two things
`cost` itself refuses are refused here with the same code, because a hard limit of the calendar is
never priced away: a scene on a day the calendar does not work, and a day beyond the overtime limit
(`ConstraintViolation`).

## Errors

On any error nothing changed (evaluator, schedule, caches, undo stack).

| Code | When |
|------|------|
| `InvalidArgument` | a day or position outside the schedule, a scene outside the universe, a swap of a scene with itself (as `apply_move`); an amount, a total or a weighted soft value that does not fit in int64 (never wrapped, never clamped) |
| `NotFound` | a scene of the move is not placed (as `apply_move`); a company move with no route in the travel matrix; `undo()` with nothing to undo |
| `ConstraintViolation` | the moved schedule breaks a calendar limit (what `cost` would refuse) |
| other | whatever `cost` would say about the moved schedule (a payment rule that refuses an actor's days) |

Error codes are the codes `apply_move`, `cost` and `score_soft` give on the moved schedule; the
tests check this by running them.

## Integer arithmetic

Money is `Money` in minor units, points are `int64`. Every sum is checked: an overflow is
`InvalidArgument`, as in `cost`. There is no floating point.

## Determinism

The result depends only on the schedule, the profile, the weights, the context and the move. No
clock, no randomness, no iteration over unordered containers.

## Complexity

With `D` the days of the horizon, `S` the scenes, `A_m` the actors of the moved scenes and `W_a`
the days actor `a` works:

- `evaluate`/`commit`: the affected days (at most two: their slots and their company moves), plus
  one pricing per actor of a moved scene over that actor's worked days `W_a`, plus an update of the
  sorted shooting-day list when a day is emptied or filled. It makes no pass over all days or all
  actors (only `create` does), which is where the saving comes from.
- `undo`: restores the saved entries; no pricing.
- `create` and `check_consistency`: one full evaluation.

## Tests (`tests/engine/delta_evaluator_test.cpp`)

- **Oracle.** Three instances (3 actors and 10 scenes, 5 actors and 18 scenes, 5 actors and 30
  scenes; calendars starting on a Monday, a Wednesday and a Saturday; hourly, flat, hourly-overtime
  and tiered-hold actors; every soft kind or only some weighted), 2000 seeded random `Relocate`
  and `Swap` moves each (6000 in all, legal or not). Each move is compared with two full
  evaluations: every component, the total, every soft line (raw and weighted) and the soft total
  must be equal; when `cost` refuses the moved schedule, `evaluate` must return the same code. The
  evaluator must be unchanged after `evaluate`. About half of the priced moves are committed so
  the walk visits many states, and `check_consistency`-style full comparisons run along the way.
- **Undo.** A walk of 50 commits and 50 undos on each instance: after every undo the evaluator
  equals the copy taken before that commit (schedule, caches, totals, undo depth); after the full
  unwind it equals the initial copy. Commit then immediate undo is the identity for 1000 moves.
- **Hand-worked cases** on the main scenario of cost_evaluator_test.cpp (totals 250000, 7500,
  6000, 18400, 2500, 13500 = 297900): a relocation with zero delta, one that closes a gap
  (-7500 hold, -6000 pickup, soft -6), and one that lowers location grouping (-1 raw, -3
  weighted).
- **Errors.** Every bad move returns the code of `apply_move` and changes nothing; a weekend gives
  `ConstraintViolation`; a missing route gives `NotFound`; an overflow (a day rate of
  6 * 10^18 paid on a second day) gives `InvalidArgument`; `create` returns the errors of `cost`.
- **Boundaries.** A move that empties a day, fills an unused day, relocates to the place the scene
  already has, swaps on one day and on two, and overlaps another call.

## Bugs found

None. The implementation that existed before the tests (header and source) agreed with the full
evaluation on all 6000 oracle moves on the first run. The tests were then checked by breaking one
cache update (`weighted_total_` after a commit): four tests fail, and pass again when restored.

## Benchmark (`tests/bench/delta_bench.cpp`)

One instance: 100 scenes, 5 actors, 4 locations, 60 days, every soft kind weighted. A fixed list of
512 seeded random moves that `cost` accepts. Nothing is committed in the first three
benchmarks, so every iteration prices from the same starting schedule.

| Benchmark | What it measures |
|-----------|------------------|
| `BM_DeltaEvaluate` | `DeltaEvaluator::evaluate(move)` |
| `BM_FullRecompute` | copy the schedule, `apply_move`, `cost` + `score_soft` of the result, and the same two on the schedule before (the delta of a full recomputation is after minus before) |
| `BM_FullRecomputeAfterOnly` | the same without pricing the schedule before: one full evaluation plus the copy (the most favourable reading for the full way) |
| `BM_DeltaCommitUndo` | `commit(move)` then `undo()`: what an optimizer pays to try a move and keep or drop it |

Machine and build: Intel Xeon @ 2.30 GHz, 1 core (virtual machine), Ubuntu 24.04, g++ 13.3.0,
`-O3 -DNDEBUG` (CMake `Release`), Google Benchmark from the distribution (its own library is built
as debug, which only affects the harness, not the code measured). Four runs of
`--benchmark_min_time=1s`; CPU time per move:

| Benchmark | CPU time per move | Moves per second |
|-----------|------------------:|-----------------:|
| `BM_DeltaEvaluate` | 31.5 - 32.8 us | about 31,000 |
| `BM_FullRecompute` | 254.4 - 263.1 us | about 3,900 |
| `BM_FullRecomputeAfterOnly` | 128.4 us (one run) | about 7,800 |
| `BM_DeltaCommitUndo` | 31.6 us (one run) | about 31,700 |

Delta evaluation is about **8x** faster than the full recomputation of before and after, and about
**4x** faster than a single full evaluation of the moved schedule.
These are numbers of one machine, not guarantees: nothing in the tests asserts on time.

Run it with `cmake --build <release dir> --target cuecut_bench` and
`cuecut_bench --benchmark_filter='BM_Delta|BM_FullRecompute'`.

### What the 8x says, and what it does not

The saving is bounded by the part of the work that scales with the whole schedule: a full
evaluation visits every day and every actor, while a delta visits at most two days and the actors of
two scenes. The instance has 5 actors and 4 locations, so every actor is in many scenes and the
"few actors" saving is smaller than it would be with a large cast of small parts. The ratio should
grow with more actors and with more days; this has not been measured (open question below).

## Limits and open questions

1. **Not thread-safe** (see above); one evaluator per thread.
2. **A location in use cannot go from 1 day to 0 days or from 0 to 1** while it still has a placed
   scene (the moved scene's own location is always used on some day), so the cache transitions that
   occur are `k -> k - 1` and `k -> k + 1` for `k >= 1`. The tests cover `2 -> 1` (hand-worked) and
   its reverse through undo.
3. **The order of company moves inside a day** is the cost model's rule; the hand-worked tests do
   not derive the company-move delta, they compare it with a full pricing.
4. **Scaling with the cast** (more actors, more days, larger instances) is not benchmarked; only
   the 100-scene instance above is.
5. **Hard constraints are not evaluated here.** An optimizer must check legality apart from the
   price (`can_place` of the constraint set), as schedule-moves.md says.
