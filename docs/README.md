# CueCut documentation

## Architecture decision records

Decisions live in `docs/adr`. New ADRs copy [0000-template.md](adr/0000-template.md),
take the next number, and are linked here in the same pull request.

| ADR | Decision |
|-----|----------|
| [0001](adr/0001-engine-is-a-pure-library.md) | The engine is a pure library with no I/O |
| [0002](adr/0002-time-is-integer-minutes-plus-day-index.md) | Time is integer minutes plus a day index; calendar dates only at the boundary |
| [0003](adr/0003-schedules-are-day-indexed-vectors.md) | Schedules are stored as day-indexed vectors, not linked lists |
| [0004](adr/0004-deterministic-results-and-seeding.md) | Results are deterministic for a given seed; seeding scheme |

## Specifications

Specifications live in `docs/specs`.

| Spec | Subject |
|------|---------|
| [testing.md](specs/testing.md) | Test naming convention, fixtures, how to run tests |
| [benchmarks.md](specs/benchmarks.md) | Running Google Benchmark, JSON and CSV output, writing benchmarks |
| [domain-model.md](specs/domain-model.md) | Scene, Actor, Location, Crew, Equipment and ProductionCalendar models, day ranges, time-of-day windows, page eighths, availability, contract, permit and calendar rules |
| [errors.md](specs/errors.md) | Status and Result, stable error codes, no exceptions across the engine boundary, logging |
