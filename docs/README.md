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

## Specifications

Specifications live in `docs/specs`.

| Spec | Subject |
|------|---------|
| [testing.md](specs/testing.md) | Test naming convention, fixtures, how to run tests |
| [benchmarks.md](specs/benchmarks.md) | Running Google Benchmark, JSON and CSV output, writing benchmarks |
| [domain-model.md](specs/domain-model.md) | Time model (Minute, Interval, DayRange, TimeSlot, CivilDate, date to day index), Scene, Actor, Location, Crew, Equipment, ProductionCalendar, Money (currency, checked arithmetic, half-up division, formatting) and TravelMatrix models, day ranges, time-of-day windows, page eighths, availability, contract, permit, calendar and travel rules |
| [cost-model.md](specs/cost-model.md) | How a schedule is priced: CostBreakdown (lines, totals by component and resource, add, subtract, diff; money never mixed with penalties), drop and pickup costing (gaps, hold or release, `min_release_days`, the decision and its lines), worked values for proposal 7.7 |
| [payment-rules.md](specs/payment-rules.md) | Payment rules: the PaymentRule interface, registry keyed by type, JSON config schema and its six distinct config error codes, costing an actor's worked and held days, the shipped actor day rules (`flat_daily`, `hourly`, `hourly_overtime`) with their formulas and worked examples, hold pay (`actor_hold`: hold day definition, contract window, runs and thresholds, worked examples), how to add a rule |
| [dynamic-bitset.md](specs/dynamic-bitset.md) | DynamicBitset: operations, tail-bits invariant, contract violations, benchmarks |
| [graph.md](specs/graph.md) | Graph: adjacency lists, bfs, dfs, reachable_from, topological sort and cycle reporting, determinism, error handling |
| [constraints.md](specs/constraints.md) | Constraint types (proposal 5.1 and 5.2), hard/soft rules, parameters, weight, rank, tags, lock kinds with targets and values, hard constraint evaluators and registry |
| [instance-json.md](specs/instance-json.md) | Instance JSON v0 draft: fields, defaults, API-only fields, errors, canonical dump |
| [problem-instance.md](specs/problem-instance.md) | ProblemInstance: indices, horizon, feasible-day domains, problem-level validation |
| [schedule.md](specs/schedule.md) | Schedule: days and slots, reverse index, add/remove/move, all-or-nothing mutators, value equality, stable hash |
| [shortest-paths.md](specs/shortest-paths.md) | WeightedGraph, Dijkstra, Floyd-Warshall, travel closure (duration and cost closed independently), unreachable pairs, overflow |
| [validator.md](specs/validator.md) | Independent validator: interface, what it checks, errors, violation order, the boundary that keeps the search out |
| [show.md](specs/show.md) | `cuecut show`: the text schedule printer, its input keys, output format, exit codes, golden files |
| [errors.md](specs/errors.md) | Status and Result, stable error codes, no exceptions across the engine boundary, logging |
| [api-v0-draft.yaml](specs/api-v0-draft.yaml) | OpenAPI 3.1 draft of the six v0 endpoints under `/api/v1`: instance, schedule, profiles, jobs; integer money and time, one error envelope |
