# CueCut documentation

## Architecture decision records

Decisions live in `docs/adr`. New ADRs copy [0000-template.md](adr/0000-template.md),
take the next number, and are linked here in the same pull request.

| ADR | Decision |
|-----|----------|
| [0001](adr/0001-engine-is-a-pure-library.md) | The engine is a pure library with no I/O |
| [0002](adr/0002-time-is-integer-minutes-plus-day-index.md) | Time is integer minutes plus a day index; time zones and timestamps only at the boundary |
| [0003](adr/0003-schedules-are-day-indexed-vectors.md) | Schedules are stored as day-indexed vectors, not linked lists |
| [0004](adr/0004-deterministic-results-and-seeding.md) | Results are deterministic for a given seed; seeding scheme |
| [0005](adr/0005-empty-scene-domains-fail-the-build.md) | An empty scene domain fails the problem build |
| [0006](adr/0006-instance-json-follows-the-engine.md) | The instance JSON follows the engine model |
| [0007](adr/0007-hard-constraints-are-evaluated-through-a-registry.md) | Hard constraints are evaluated through a registry of evaluators |
| [0008](adr/0008-the-validator-is-independent-of-the-search.md) | The validator is independent of the search: own target, closed include list, CI grep |
| [0009](adr/0009-civil-dates-convert-to-day-indices-in-the-engine.md) | Civil dates convert to day indices inside the engine, by integer arithmetic |
| [0010](adr/0010-schedule-keeps-a-dense-reverse-index.md) | A schedule keeps a dense reverse index and does not police scheduling rules |
| [0011](adr/0011-actor-day-pay-is-priced-from-on-call-minutes.md) | Actor day pay is priced from on-call minutes (first scene start to last scene end), rounded half up once per amount |
| [0012](adr/0012-hold-pay-is-a-separate-rule-priced-per-hold-day.md) | Hold pay is a separate rule, priced per hold day from the caller's held days and the contract window; the threshold is marginal and counts a run between two worked days |
| [0013](adr/0013-drop-and-pickup-is-a-dynamic-program-over-working-days.md) | Drop and pickup is a dynamic program over an actor's working days; a tie is held; the re-start cost is charged with the pickup fee; gaps count shooting days |
| [0014](adr/0014-company-moves-are-priced-from-the-closure-by-an-hourly-rate-plus-a-fixed-charge.md) | Company moves are priced from the travel closure's minutes at an hourly rate (rounded half up once per move) plus a fixed charge per move; a move with no route is `NotFound`, never zero |
| [0015](adr/0015-overtime-is-priced-per-actor-day-beyond-the-calendars-regular-day.md) | Overtime is priced per actor and day from the actor's own span beyond the calendar's regular day (rate, whole-percentage multiplier, rounded half up once), as money only and never a penalty; a day past the calendar's limit is `ConstraintViolation`, an actor in overtime with no terms is `NotFound` |
| [0016](adr/0016-the-schedule-cost-is-assembled-from-a-pricing-profile-and-every-priced-thing-is-counted-once.md) | The schedule cost is assembled from a pricing profile; every priced thing is counted once, as money, and a complete schedule is priced or an error is returned (a location is one flat fee per day used; a tiered hold with release is refused; an overtime has exactly one source) |
| [0017](adr/0017-soft-penalties-are-unitless-points-with-integer-weights-and-linear-rank-conversion.md) | Soft penalties are unitless points, never money; weights are integers; a user's ranking becomes weights by the linear rule `(n - rank + 1) x 100`; an overflow is an error; company moves, overtime and hold days are priced as money and are not soft kinds |
| [0018](adr/0018-moves-are-relocate-and-swap-each-with-an-exact-inverse.md) | Schedule moves are `Relocate` and `Swap`; `apply_move` returns the exact inverse, all-or-nothing; a move does not decide legality |
| [0019](adr/0019-sunrise-and-sunset-are-day-range-periods-in-the-production-calendar.md) | Sunrise and sunset are optional day-range periods in the production calendar (`daylight_periods`, integer minutes, overlap is an error, a day without data has none) |
| [0020](adr/0020-soft-kinds-take-extra-inputs-through-a-context-object-and-the-new-kinds-weigh-zero-in-the-builtin-profiles.md) | Soft kinds take extra inputs (preferred days, a baseline schedule) through an optional `SoftContext`; `PreferredDates` and `ScheduleDisruption` are the fourth and fifth kinds and weigh 0 in the five built-in profiles |

## Specifications

Specifications live in `docs/specs`.

| Spec | Subject |
|------|---------|
| [testing.md](specs/testing.md) | Test naming convention, fixtures, how to run tests |
| [benchmarks.md](specs/benchmarks.md) | Running Google Benchmark, JSON and CSV output, writing benchmarks |
| [domain-model.md](specs/domain-model.md) | Time model (Minute, Interval, DayRange, TimeSlot, CivilDate, date to day index), Scene, Actor, Location, Crew, Equipment, ProductionCalendar (including sunrise and sunset), Money (currency, checked arithmetic, half-up division, formatting) and TravelMatrix models, day ranges, time-of-day windows, page eighths, availability, contract, permit, calendar and travel rules |
| [cost-model.md](specs/cost-model.md) | How a schedule is priced: CostBreakdown (lines, totals by component and resource, add, subtract, diff; money never mixed with penalties), drop and pickup costing (gaps, hold or release, `min_release_days`, the decision and its lines), company moves (closure minutes at an hourly rate plus a fixed charge, no route is an error), overtime (minutes beyond the calendar's regular day, priced per actor as money only, never a penalty; a day past the calendar's limit is an error), location fees, the full schedule cost (`cost`, `CostProfile`), worked values for proposal 7.7 |
| [delta-evaluation.md](specs/delta-evaluation.md) | Delta evaluator: cost and soft change of a Move without recomputing the schedule, caches, commit/undo, errors, oracle tests, benchmark numbers |
| [payment-rules.md](specs/payment-rules.md) | Payment rules: the PaymentRule interface, registry keyed by type, JSON config schema and its six distinct config error codes, costing an actor's worked and held days, the shipped actor day rules (`flat_daily`, `hourly`, `hourly_overtime`) with their formulas and worked examples, hold pay (`actor_hold`: hold day definition, contract window, runs and thresholds, worked examples), how to add a rule |
| [dynamic-bitset.md](specs/dynamic-bitset.md) | DynamicBitset: operations, tail-bits invariant, contract violations, benchmarks |
| [graph.md](specs/graph.md) | Graph: adjacency lists, bfs, dfs, reachable_from, topological sort and cycle reporting, determinism, error handling |
| [constraints.md](specs/constraints.md) | Constraint types (proposal 5.1 and 5.2), hard/soft rules, parameters, weight, rank, tags, lock kinds with targets and values, hard constraint evaluators and registry (availability, contract, dependencies, daily hour limit, turnaround, daylight window, permit restrictions) |
| [instance-json.md](specs/instance-json.md) | Instance JSON v0 draft: fields, defaults, API-only fields, errors, canonical dump |
| [problem-instance.md](specs/problem-instance.md) | ProblemInstance: indices, horizon, feasible-day domains, problem-level validation |
| [preprocessing.md](specs/preprocessing.md) | Preprocessing: dependency order, schedulable days (domain, locked day, calendar, contract, location availability, permit dates, daylight), the empty-domain error naming scene and factor, travel closure, scene clusters |
| [schedule.md](specs/schedule.md) | Schedule: days and slots, reverse index, add/remove/move, all-or-nothing mutators, value equality, stable hash |
| [schedule-moves.md](specs/schedule-moves.md) | Schedule moves: `Relocate` and `Swap`, `apply_move` and its exact inverse, `undo_move`, `affected_days`, error codes, worked examples |
| [soft-constraints.md](specs/soft-constraints.md) | Soft constraints: the five kinds (shooting days, location grouping, actor idle gaps, preferred dates, schedule disruption), the `SoftContext` that carries preferred days and a baseline schedule, raw versus weighted points, `ranks_to_weights` and `weights_from_ranks`, the five built-in profiles (the two new kinds weigh 0), `score_soft` and overflow; company moves, overtime and hold days are money, not soft kinds |
| [shortest-paths.md](specs/shortest-paths.md) | WeightedGraph, Dijkstra, Floyd-Warshall, travel closure (duration and cost closed independently), unreachable pairs, overflow |
| [validator.md](specs/validator.md) | Independent validator (including daylight and permit checks): interface, what it checks, errors, violation order, the boundary that keeps the search out |
| [show.md](specs/show.md) | `cuecut show`: the text schedule printer, its input keys, output format, exit codes, golden files |
| [errors.md](specs/errors.md) | Status and Result, stable error codes, no exceptions across the engine boundary, logging |
| [api-v0-draft.yaml](specs/api-v0-draft.yaml) | OpenAPI 3.1 draft of the six v0 endpoints under `/api/v1`: instance, schedule, profiles, jobs; integer money and time, one error envelope |
