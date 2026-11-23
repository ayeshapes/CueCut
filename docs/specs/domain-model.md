# Domain model: scenes

Types live in `engine/include/cuecut/engine/`. All days are project-relative
`DayIdx` values (day 0 is the project start, ADR 0002); all other references are
dense indices from an `IdMap` (ADR 0003 and M1-01). Time is integer minutes.

## Day ranges (`day_interval.hpp`)

A `DayInterval` is **half-open**: `{start, end}` covers `start` up to but not
including `end`. `{5, 8}` is days 5, 6, 7; the single day `d` is `{d, d + 1}`. A
set of dates is a list of such ranges.

`normalize_day_intervals` gives the canonical form: empty ranges dropped, sorted
by start, overlapping **and touching** ranges merged (`{1,3}` + `{3,5}` becomes
`{1,5}`), invalid ranges (`start > end` or negative) rejected.

> TODO(M1-02): `DayInterval` is the smallest stand-in for the time model's
> `Interval`. M1-02 replaces it; the half-open convention stays.

## Scene (`scene.hpp`)

| Field | Meaning | Rule checked by `validate()` |
|-------|---------|------------------------------|
| `external_id` | id from the source data | not empty |
| `description` | free text | none |
| `location` | `LocationIdx` | must be set (valid index) |
| `actors` | `ActorIdx` list | valid indices, no duplicates; may be empty |
| `page_eighths` | script length, eighths of a page (11 = 1 3/8) | `>= 0` |
| `interior_exterior` | `Interior`, `Exterior` | known enum value |
| `day_night` | `Day`, `Night` | known enum value |
| `duration_minutes` | estimated shooting time | `> 0` |
| `date_restrictions` | permitted and prohibited day ranges | every range valid and non-empty |
| `priority` | plain integer | none (direction defined by the objective, later ticket) |
| `daylight` | optional `DaylightWindow` | offsets between 0 and 1440 |
| `special_requirements` | free-text tags | no empty tag |
| `dependencies` | `SceneIdx` list: scenes to shoot before this one | valid indices, no duplicates |

`validate()` returns the **first** problem as `InvalidArgument`: the message names
the field ("duration must be positive minutes"), the context names the scene and
value ("scene S-101: duration_minutes=0"). Checks needing the whole problem (a
dependency that points at a scene that exists, cycles, self-dependency) belong to
problem-level validation in a later ticket.

### Date restrictions

- `permitted` **empty**: no restriction; every day is permitted.
- `permitted` set: only days inside one of its ranges.
- `prohibited`: days inside one of its ranges are never allowed, even if also
  permitted (**prohibited wins**).

`DateRestrictions::allows(day)` implements exactly this.

### Daylight window

`DaylightWindow{minutes_after_sunrise, minutes_before_sunset}`: the scene may
start no earlier than sunrise + the first offset and must end no later than
sunset - the second. Sunrise and sunset come from calendar data in a later
ticket; this type only carries the rule.

### Page counts (`page_count.hpp`)

Stored as integer eighths. `format_page_eighths` and `parse_page_eighths` are
exact inverses for every `n >= 0`. Forms: `2`, `3/8`, `1 3/8`. Fractions are
always in eighths and never reduced: 4 eighths is `4/8`, not `1/2`.
