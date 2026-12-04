# 0019. Sunrise and sunset are optional day-range periods in the production calendar

- **Status:** Proposed
- **Date:** 2026-12-04
- **Tickets:** A5 (A6 implements the `DaylightWindow` constraint on top of it)

## Context

`DaylightWindow` says a scene must start after sunrise + N minutes and end before sunset - M
minutes. A scene or a location carries N and M, but the model holds no sunrise or sunset, so the rule
cannot be checked. The engine knows no dates, no time zones and no latitude (ADR 0002), so it cannot
compute the sun; the boundary must supply the times. They change slowly through the year and are the
same for every location of a production (the MVP has one shooting region). The instance JSON is
strict and its sample, `tests/fixtures/sample.json`, is copied byte for byte into the mock (ADR 0006),
so the new data must be optional and absent by default. Time is integer minutes, no floating point.

## Decision

- **Where it lives.** In `ProductionCalendar`, as `Spec::daylight_periods`, a list of
  `DaylightPeriod{DayRange days, Interval daylight}`. `daylight` is `[sunrise, sunset)` in minutes
  of the day. It is the calendar's business, not the location's: one table serves every scene.
- **Validity.** `days` is a non-empty half-open range; `0 <= sunrise < sunset <= 1440` (a non-empty
  `Interval`, so the light never crosses midnight). Ranges may be given in any order and may touch
  (`[0, 10)` and `[10, 20)`), but **two ranges sharing a day are an error**, not resolved by a
  precedence rule. `create` returns `InvalidArgument` naming both ranges.
- **Query.** `daylight_for_day(day)` returns the `Interval`, or nothing when no range covers the day
  or the day is invalid. It answers for non-working days too. Nothing means "no data", which the
  constraint will have to treat as its own case (A6), never as "all day".
- **Optional.** The list is empty by default. In JSON it is `production_calendar.daylight_periods`,
  an array of `{start_day, end_day, sunrise_minute, sunset_minute}`, all four required. Absent and
  `[]` are the same; a dump leaves the field out when the list is empty and writes it sorted by first
  day otherwise. A document without the field loads, and dumps, exactly as before.
- **Name.** `daylight_periods`, not `daylight`: scenes and locations already have a `daylight`
  object that means a rule (offsets), and the two must not be confused.

## Alternatives considered

- **Sunrise and sunset on each location.** Matches where the sun is, but repeats the table per
  location, and the MVP has one region. A location may need its own table later; this does not
  prevent it.
- **A value for every day (`day_count` entries).** Simplest lookup, but a long, repetitive document
  and a field that must agree with `day_count`. Ranges keep it short and match how availability is
  written.
- **Compute sunrise and sunset from a date and a latitude.** Needs dates, time zones and floating
  point, all of which the engine refuses (ADR 0002).
- **Let a later range override an earlier one.** Hides mistakes; the rest of the loader rejects
  contradictions rather than ranking them.
- **Reuse `daylight` in the calendar object.** Shorter, but the same word would then mean a rule in
  one place and data in another.

## Consequences

### Benefits

- Existing documents, fixtures and golden files do not change.
- One small table, validated once, lets the constraint and the validator read the same data.

### Trade-offs we accept

- One table for the whole production: a shoot across regions needs a per-location table, which
  would be a new ADR.
- The importer or API must fill the table from the project's dates and place; the engine does not
  check it against reality.
- `api-v0-draft.yaml` must gain the field before the API can send it (the loader already accepts it).
