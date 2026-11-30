# 0002. Time is integer minutes plus a day index

- **Status:** Accepted
- **Date:** 2026-11-22
- **Tickets:** M0-01, M1-02 (amended; see [0009](0009-civil-dates-convert-to-day-indices-in-the-engine.md))

## Context

Schedules are built from scene durations, call times, turnarounds, holds and
company moves, all at minute resolution. The README forbids floating point in
cost or time code. Calendar dates, time zones and daylight saving make
arithmetic ambiguous, and the engine must be deterministic.

## Decision

- A **duration** or offset is a signed 32-bit count of minutes.
- A **day index** is a signed 32-bit count of calendar days from the schedule's
  start (day 0); it is never negative. A **time point** is a day index plus a
  minute of day in `[0, 1440)`. The type `Minute` also accepts 1440, the midnight
  that ends a day, so a half-open interval can run to the end of the day. A shift
  that crosses midnight ends on the next day index.
- The engine knows nothing about time zones, DST or clocks. Every day is exactly
  1440 minutes. It does know the proleptic Gregorian calendar as pure integer
  arithmetic: `CivilDate`, `to_day_idx` and `to_date` convert a date to and from
  a day index relative to an explicit production start date (ADR 0009).
- Time zones, local timestamps and display labels exist only at the boundary
  (importer, API, CLI, web). A boundary `CalendarMapping` (start date plus an
  explicit time zone) decides which civil date a timestamp falls on and hands
  the engine a `CivilDate`. Production labels such as "Shoot Day 12" are derived
  there too.
- Sub-minute input is rounded at the boundary by a documented rule, never inside the engine.
- Arithmetic that could overflow returns an error `Status`; it never wraps silently.

## Alternatives considered

- **`std::chrono` time points and time zones in the engine.** Rejected:
  pulls dates and the tz database into the engine and makes results depend on tz data.
- **Unix timestamps in seconds.** Rejected: false precision, and day
  boundaries need division and a time zone everywhere.
- **Minutes since epoch with no day index.** Rejected: day-based rules (hours per
  day, turnaround, company moves) would divide constantly, and the day index
  is also the position in the schedule (ADR 0003).
- **Floating-point hours.** Rejected by project rule.

## Consequences

### Benefits

- Exact, deterministic, cheap arithmetic and comparisons.
- Day-based rules and bucketing are trivial.
- The engine is testable without calendars or time zones.

### Trade-offs we accept

- The boundary must map timestamps to civil dates correctly; that code is a bug surface and needs
  its own tests. The date arithmetic itself is in the engine and tested there.
- On DST change days the real elapsed time is 23 or 25 hours but the engine sees
  24. The boundary must handle those days, and we accept the approximation inside the engine.
- Non-working days (weekends, holidays) occupy day indices as unavailable days, so
  day indices are not shoot-day numbers.
- Resolution is one minute.
