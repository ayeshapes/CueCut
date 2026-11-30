# 0009. Civil dates convert to day indices inside the engine, by integer arithmetic

- **Status:** Proposed
- **Date:** 2026-11-29
- **Tickets:** M1-02

## Context

ADR 0002 made the day index the engine's only notion of a day and kept calendar dates out of the
engine entirely: a boundary `CalendarMapping` was to convert between day indices and dates. M1-02
asks for the opposite split of the pure part: date to day index and back, relative to a production
start date, in `engine/`, proleptic Gregorian, integer arithmetic only, with leap years correct.

The reasons to have it in the engine are practical. The conversion is deterministic integer
arithmetic with no I/O, so it fits ADR 0001. Every boundary (importer, API, CLI, validator output)
needs the same conversion, and four copies of leap-year code are four places for a silent
off-by-one in every date of a schedule. Putting it in the engine gives one implementation and one
test suite. The part of ADR 0002 that does not move is time zones and daylight saving, which are not
integer arithmetic over days and stay at the boundary.

## Decision

- The engine provides `CivilDate` (proleptic Gregorian, years 1 to 9999, always a real date),
  `is_leap_year`, `days_in_month`, `to_day_idx(production_start, date)` and
  `to_date(production_start, day)` in `civil_date.hpp`. Pure functions of their arguments: no
  clock, no global start date, no calendar object, no parsing or formatting.
- A day is one calendar day. The engine still knows nothing about time zones or daylight saving, and
  every day is 1440 minutes. The boundary still decides which civil date a timestamp falls on.
- A date before the production start has no day index: `to_day_idx` returns `InvalidArgument`.
  Day indices are never negative.
- The supported range is years 1 to 9999. `to_date` computes in 64 bits and returns
  `InvalidArgument` for a day past 9999-12-31, so no input can overflow or wrap (ADR 0002).
- The algorithm is the standard integer days-from-civil method (1 March based year, 400-year eras of
  146097 days). It is checked by hand-computed unit tests and by a full walk of all 3,652,059
  supported dates against an independently written month table.
- The time types are `Minute`, `Interval`, `DayRange` and `TimeSlot` (`time_model.hpp`). The
  schedule's existing `Slot` (a scene placed on a day, `schedule.hpp`) keeps its name, so the new
  time span is called `TimeSlot`. `DayIdx` is the existing `Idx<DayTag>` from M1-01; it is reused,
  not redefined.

## Alternatives considered

- **Keep dates at the boundary only (ADR 0002 as first written).** Rejected: every boundary would
  carry its own leap-year code, and the validator and CLI could not print the dates of a schedule
  without a fifth copy.
- **`std::chrono::year_month_day` and `sys_days`.** The calendar types need no time zone, so ADR
  0002's objection to chrono does not apply to them. Not chosen because the ticket asks for plain
  integer arithmetic, and the conversion needs an explicit bounded range and `Status` errors for
  invalid input; the wrapper would be about as long as the algorithm itself. Revisit if the
  hand-written algorithm ever needs more than conversion.
- **Rename the existing `Slot` to free the name.** Rejected: it touches the schedule, validator, CLI
  and their tests, outside this ticket. Two types named `Slot` in one namespace is also an ODR hazard
  (it was caught by AddressSanitizer while writing this ticket), which is why the new type is not
  merely wrapped in a different header.
- **An unbounded year range.** Rejected: nothing in film production needs it, and a fixed range
  makes the overflow argument one line.

## Consequences

### Benefits

- One date implementation and one test suite for the whole system, covering the leap-year rules.
- The engine can print and parse-free-convert the dates of a schedule without help from a boundary.
- No new dependency; still pure and deterministic.

### Trade-offs we accept

- The engine now knows the Gregorian calendar. ADR 0002's "knows nothing about calendar dates" is
  narrowed to "knows nothing about time zones, daylight saving or clocks".
- For a while two parallel half-open range types existed (the `DayInterval` and `MinuteWindow`
  stand-ins beside `DayRange` and `Interval`). They were retired when the scene, actor, location,
  crew, equipment, calendar and lock models moved to `DayRange` and `Interval` (M1-02).
- Years outside 1 to 9999 cannot be represented.
