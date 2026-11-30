# 0006. The instance JSON follows the engine model

- **Status:** Proposed
- **Date:** 2026-11-28
- **Tickets:** M1-17

## Context

The Early Look API draft (`api-v0-draft.yaml`) described an instance before the
engine model existed. The engine now loads and dumps a `ProblemInstance` as JSON,
and the API must use one shape with it. Hard constraints are never relaxed
silently, and the engine knows no calendar dates (ADR 0002).

## Decision

`Instance` is the engine document plus two API-only fields. Where the draft and
the engine differ:

| # | Difference | Chosen shape |
|---|------------|--------------|
| 1 | Draft `calendar` is a date mapping; the engine has a working calendar | Both. `calendar` stays; `production_calendar` is added and required |
| 2 | Draft lists `shooting_days`; the engine derives them | Draft, API only. The loader rejects entries that disagree; dumps omit them |
| 3 | Draft `Actor.name`; the engine has none | Draft: `Actor` gains `name` |
| 4 | `Location.availability` missing from the draft | Engine: required |
| 5 | Location permit, setup, daylight, rate card missing | Engine: optional |
| 6 | Actor contract days, rate card, drop and pickup missing | Engine: optional |
| 7 | Scene date restrictions, daylight, special requirements missing | Engine: optional |
| 8 | Draft caps scene duration at 1440; the engine does not | Engine: cap removed |
| 9 | Draft says a dependency is on an earlier day; the engine allows an earlier slot | Engine |
| 10 | Neither bounds the horizon | New: `day_count <= 36600` |
| 11 | Neither the draft nor `ProblemInstance` rejects repeated ids | The loader rejects them |
| 12 | Draft references by id; the engine by index | Draft on the wire; position is the index |
| 13 | Draft requires fields the engine would default (`actor_ids`, `page_eighths`, `interior_exterior`, `day_night`, `priority`) | Draft: still required |
| 14 | Draft availability is sorted and merged; the engine accepts any order | Any order accepted; output is normalized |

The loader is strict: unknown fields, duplicate keys and empty ranges are errors.

## Alternatives considered

- **Replace `calendar` and `shooting_days` with the engine calendar.** One source
  of truth, but the web app needs dates and daily hours and the engine cannot
  produce dates.
- **A separate engine file format, mapped by the API.** Two schemas to keep in
  step, for no present gain.
- **Ignore unknown fields.** A misspelt restriction would silently disappear.

## Consequences

### Benefits

- One document serves the CLI, the tests, the API and the mock sample.

### Trade-offs we accept

- `shooting_days` repeats the calendar, and the API must derive it.
- Load then dump drops `calendar`, so whoever stores dates must keep them.
- Adding a field means changing the loader, the dump and the schema together;
  older loaders reject newer documents.
- Duplicate JSON ids are checked in the loader only, not by `ProblemInstance`.
