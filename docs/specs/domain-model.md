# Domain model: scenes, actors, locations, crew, equipment and the production calendar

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

## Actor (`actor.hpp`)

Built with `Actor::create(Actor::Spec)`, which validates and normalizes, so an
`Actor` always satisfies its invariants.

| Field | Meaning |
|-------|---------|
| `external_id` | not empty |
| `availability` | day ranges, **always normalized** (sorted, merged, non-overlapping) |
| `contract_start`, `contract_stop` | optional days, **both inclusive** |
| `rate_card_ref` | reference resolved later by the cost model; empty = unresolved |
| `drop_and_pickup` | `allowed` flag plus `pickup_fee_ref` (empty = no fee) |

### Choices to know about

1. **Empty availability means never available.** Availability must be stated,
   not assumed: an actor with no ranges can work on no day. This is the opposite
   of a scene's empty `permitted` list (which means "any day"), on purpose: a
   missing availability record must not silently make an actor free every day.
2. **Contract days are inclusive.** The stop day is the last contracted day.
   With no start the contract is open to the past, with no stop open to the
   future, with neither there is no contract limit (always within contract).
3. **Availability and contract are separate questions.** `is_available`,
   `is_within_contract` and `next_available_day` each answer one; callers combine
   them. `next_available_day(day)` returns `day` itself if available, the start of
   the next range otherwise, or nothing.
4. **Invalid days** (negative or default `DayIdx`) are never available, never
   within contract, and have no next available day.
5. A contract that stops before it starts is rejected by `create`.

## Time-of-day windows (`minute_window.hpp`)

A `MinuteWindow` is a span of minutes within **one day**, half-open like
`DayInterval`: `{start, end}` covers `start` up to but not including `end`.
09:00 to 17:30 is `{540, 1050}`; a window that runs to midnight ends at 1440
(`{1320, 1440}` is 22:00 to midnight). Valid means `0 <= start <= end <= 1440`.

`normalize_minute_windows` gives the canonical form with the same rules as
`normalize_day_intervals` (empty dropped, sorted, overlapping **and touching**
windows merged). Both functions share one sort-and-merge step
(`range_merge.hpp`), so the merge rule exists in exactly one place.

> TODO(M1-02): `MinuteWindow` is a stand-in, like `DayInterval`, until the time
> model arrives. The half-open convention stays.

### Decision: a window that crosses midnight is rejected, not split

A window with `end < start` (22:00 to 02:00 written as `{1320, 120}`) is
**rejected** with `InvalidArgument`; the message says the window cannot cross
midnight and to split it into one window per day. It is not split automatically.

Why reject:

- A split needs a second window on the *next* day, and the engine cannot know
  that day is permitted or worked. Splitting silently would invent a permit or a
  shift the data never stated (errors.md rule 4: failures are never silent).
- It keeps every window attached to exactly one day, so lookups stay a single
  comparison on a day index and a minute range.
- An end of `0` is also rejected (it is before the start); write `1440` to mean
  "until midnight".

A caller who really means an overnight permit states both halves: `{1320, 1440}`
and `{0, 120}`. These are two windows on the same day, not one overnight shoot:
`is_permitted(day, {1380, 1500})` is false (the window itself is invalid).
Night shoots that span two day indices are a later ticket.

## Location (`location.hpp`)

Built with `Location::create(Location::Spec)`, which validates and normalizes.

| Field | Meaning |
|-------|---------|
| `external_id` | not empty |
| `name`, `address` | free text, may be empty |
| `availability` | day ranges, **always normalized**; **empty means never available** |
| `permit` | `permitted_dates` (day ranges) and `time_windows` (minute windows), both normalized; **empty means no restriction** |
| `setup_minutes` | optional, `0..1440`; unset means `Location::kDefaultSetupMinutes` (0) |
| `daylight` | optional `DaylightWindow`, the same type and `0..1440` rule as `Scene` |
| `rate_card_ref` | resolved later by the cost model; empty = unresolved |

Queries (`is_available`, `is_permitted`, `setup_minutes`):

- `is_available(day)`: the day is in the availability. Invalid day: false.
- `is_permitted(day, window)`: the day is permitted **and** the window lies
  entirely inside **one** permit time window. Adjacent permit windows are merged
  first, so `08:00-12:00` plus `12:00-17:00` permits `10:00-15:00`; a shoot that
  spans a real gap between two windows is not permitted. False for an invalid
  day, an invalid window (outside the day or crossing midnight) and an empty
  window (nothing is being shot). Says nothing about availability.
- `setup_minutes()`: the stated value, or the default. `stated_setup_minutes()`
  returns the optional itself, so a caller can use its own fallback (for example
  the calendar's `buffers().setup_minutes`) and tell "stated 0" from "not stated".

### Choices to know about

1. **Availability and permit have opposite empty rules, on purpose.** Availability
   is stated, not assumed (an empty list means never), as for `Actor`. A permit is
   a restriction (an empty list means unrestricted), as for a scene's
   `DateRestrictions`. A location with no permit paperwork is not blocked.
2. **Availability and permit are separate questions.** Callers combine them.
3. **Midnight-crossing permit windows are rejected** (see above). The error names
   the window: context `location L-1: time_windows[1]: start=1320, end=120`.
4. **Default setup time is 0 minutes.** It is a named constant, not a guess about
   real sets; the importer or calendar supplies real numbers.
5. Day ranges reuse `normalize_day_intervals`; the new `contains_day` does the
   binary search for availability and permitted dates.

## Crew and Equipment (`crew.hpp`, `equipment.hpp`)

**Stubs.** Release 2 backlog: the MVP scheduler ignores both. They hold and
validate data only; each header carries a comment saying so. There is no
`is_available()`, no capacity accounting and no constraint logic: what an empty
availability means, and how equipment capacity is consumed, are Release 2
decisions.

| Type | Fields | `create()` rejects |
|------|--------|--------------------|
| `Crew` | `external_id`, `availability` (normalized), `rate_card_ref` | empty id; invalid availability range |
| `Equipment` | the same, plus `capacity` (default 1) | empty id; invalid availability range; `capacity < 1` |

Both normalize availability with `normalize_day_intervals`, like `Actor` and
`Location`. The error context names the type and id (`crew C-1: start=8, end=2`).

## ProductionCalendar (`production_calendar.hpp`)

When the company works. Built with `ProductionCalendar::create(Spec)`.

| Field | Meaning |
|-------|---------|
| `day_zero_weekday` | weekday of day 0 (see choices) |
| `weekly_hours` | one `{weekday, hours}` per working weekday; a weekday not listed is off |
| `non_working_dates` | day ranges, normalized |
| `exceptional_working_days` | `{day, hours}`: worked although the weekday is off, or on different hours |
| `meal_breaks` | `{earliest_start, latest_start, length_minutes}` |
| `max_daily_working_minutes` | optional cap on net minutes in a day, `1..1440` |
| `overtime_limit_minutes` | minutes allowed past a day's regular end, `0..1440` |
| `min_turnaround_minutes` | minimum rest between two working days, `0..1440` |
| `buffers` | `setup_minutes` (assumed for a location that states none) and `transition_minutes`, each `0..1440` |

Queries: `is_working_day(day)`, `day_capacity_minutes(day)`,
`windows_for_day(day)`, `list_working_days(from, to)`, plus `weekday_of(day)` and
`meal_minutes_for_day(day)`. Invalid days are never working days (capacity 0, no
windows).

### Which days work

A day works when it is **not** in `non_working_dates` **and** (it is an
exceptional working day **or** its weekday has hours). An exceptional day
overrides its weekday's hours. A day that is both non-working and exceptional is
a contradiction and is **rejected** by `create`, not resolved by a hidden
precedence rule.

### Capacity and meals

`day_capacity_minutes` = the day's hours, minus the meal breaks taken that day,
capped by `max_daily_working_minutes` when set. Overtime is not included.

A meal is **taken** on a day when it fits: some start in its start window that is
no earlier than the day's start and the previous meal's end, with the meal ending
by the day's end. Meals are tried in canonical order (earliest start, latest
start, length) and placed as early as possible; one that cannot be placed is
skipped (a 4-hour morning has no lunch). So meals never overlap and capacity is
never negative.

### Choices to know about

1. **The weekday of day 0 is input.** The engine knows no dates (ADR 0002), yet
   weekdays need an anchor. The boundary derives `day_zero_weekday` from the
   project start date (`CalendarMapping`).
2. **`windows_for_day` returns the day's hours as one window; meals are not cut
   out.** Where a meal falls inside its start window is the scheduler's choice, so
   the calendar only knows how much time it removes. The return type is a vector
   so a later ticket can split a day without changing the signature.
3. **`list_working_days(from, to)` is half-open**, `[from, to)`, like `DayInterval`.
   `from == to` is empty; a reversed or invalid range is `InvalidArgument`.
4. **No window crosses midnight.** Hours with end before start are rejected (the
   message says so), as are empty hours and times outside `0..1440`. Night shoots
   are out of scope for the MVP.
5. **Carried data.** `overtime_limit_minutes`, `min_turnaround_minutes` and
   `buffers` are validated and stored for the scheduler and validator in later
   tickets; no calendar query uses them. `max_daily_working_minutes` does limit
   `day_capacity_minutes`.
6. **An empty configuration is valid** (no working days), because exceptional days
   alone can define a calendar.

### Example (used by the tests)

Day 0 is a Monday. Mon and Tue 07:00-17:00, Wed off, Thu 08:00-16:00, a short
Fri 08:00-13:00, plus an exceptional first Saturday 09:00-15:00.

| Day | Weekday | Works | Capacity |
|----:|---------|:-----:|---------:|
| 0 | Mon | yes | 600 |
| 1 | Tue | yes | 600 |
| 2 | Wed | no | 0 |
| 3 | Thu | yes | 480 |
| 4 | Fri | yes | 300 |
| 5 | Sat | yes (exception) | 360 |
| 6 | Sun | no | 0 |
| 12 | Sat | no | 0 |
