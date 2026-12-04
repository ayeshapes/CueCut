# Domain model: scenes, actors, locations, crew, equipment, the production calendar, money and travel

Types live in `engine/include/cuecut/engine/`. All days are project-relative
`DayIdx` values (day 0 is the project start, ADR 0002); all other references are
dense indices from an `IdMap` (ADR 0003 and M1-01). Time is integer minutes.

## Time model (`time_model.hpp`, `civil_date.hpp`)

The one representation of time (ADR 0002, ADR 0009). Everything is a 32-bit integer: no float or
double, no clock, no time zone. All types are built with `create()` (or are plain values), return
`Status` instead of throwing, and are `noexcept`.

| Type | Meaning | Valid |
|------|---------|-------|
| `Minute` | minutes since midnight; `540` is 09:00 | `0 <= value <= 1440` |
| `DayIdx` | calendar days since the production start (`ids.hpp`, M1-01); day 0 is the start date | `>= 0` |
| `Interval` | half-open `[start, end)` of `Minute` within **one** day | `0 <= start <= end <= 1440` |
| `DayRange` | half-open `[start, end)` of `DayIdx` | `0 <= start <= end` |
| `TimeSlot` | a `DayIdx` plus an `Interval`: a span of time on one day | valid day |
| `CivilDate` | a proleptic Gregorian date, years 1 to 9999 | a real date |

`Interval` and `DayRange` are the same template, `HalfOpenRange<Point>`, so the two cannot drift
apart. A default-constructed `Minute` or `DayIdx` is invalid (-1).

### Minute 1440

`Minute{1440}` is the midnight that **ends** a day, the same instant as minute 0 of the next day.
It is valid so an interval can run to the end of the day (`{1320, 1440}` is 22:00 to midnight). No
interval contains minute 1440 itself, because every interval ends at 1440 or earlier and the end
is excluded. A time point in the ADR 0002 sense (a day plus a minute of that day) is `0..1439`.

### Half-open ranges

`[start, end)` holds `start` and excludes `end`. `[540, 1050)` is 09:00 to 17:30, 510 minutes;
days `[5, 8)` are days 5, 6 and 7; a single day `d` is `[d, d + 1)`.

| Helper | Rule |
|--------|------|
| `length()` | `end - start`; cannot overflow because both bounds are `>= 0` |
| `empty()` | `start == end` |
| `contains(point)` | `start <= point < end`; false for every point outside, valid or not |
| `contains(range)` | the other range is **non-empty** and lies inside this one (see below) |
| `overlaps(other)` | `max(starts) < min(ends)`: at least one shared point |
| `adjacent_to(other)` | both non-empty and one ends exactly where the other starts |
| `intersection(other)` | `[max(starts), min(ends))`, or `nullopt` when no point is shared |

Boundary cases, all pinned by tests:

- **Touching ranges do not overlap.** `[10,20)` and `[20,30)` share no minute: `overlaps` is false,
  `adjacent_to` is true, `intersection` is `nullopt`. `[10,20)` and `[19,30)` overlap by minute 19
  only; the intersection is `[19,20)`, length 1. A gap of one (`[10,20)` and `[21,30)`) is neither
  overlapping nor adjacent.
- **An empty range contains nothing**: no point, no range (itself included), and it is contained by
  no range either. It overlaps nothing, touches nothing and intersects nothing, wherever it sits
  (`[15,15)` inside `[10,20)` included). So `intersection` is `nullopt` whenever either side is empty.

`contains(range)` returns false for an empty argument on purpose. Set theory would say every range
contains the empty set, but a schedule asks "is this span inside the permit window?" and an empty
span places nothing; this matches `Location::is_permitted`, which is false for an empty window.

Ordering (`<=>`) is by start, then end, so sorted ranges are deterministic (ADR 0004).

### Construction errors

`InvalidArgument` (the message names the rule, the context shows `start=..., end=...`) when:

- a bound is not valid (`Minute` outside 0..1440, negative or default-constructed `DayIdx`), or
- `end < start`. A range that would cross midnight (`{1320, 120}`) is rejected.

`TimeSlot::create` returns `InvalidArgument` for an invalid day. Its `overlaps` is false across
different days, and `contains(day, minute)` is true only on its own day. A `TimeSlot` is **not** the
schedule's `Slot` (`schedule.hpp`, a scene placed on a day): it says only *when*.

### Arithmetic

`add_minutes(minute, delta)` and `add_days(day, delta)` compute in 64 bits and return
`InvalidArgument` when the start is invalid or the result leaves `0..1440` (minutes) or
`0..2^31-1` (days). Nothing wraps (ADR 0002). Landing exactly on 1440 is allowed.

### Dates and day indices (`civil_date.hpp`)

`CivilDate::create(year, month, day)` accepts years 1 to 9999 and real days: 29 February exists only
in a leap year. `InvalidArgument` otherwise; the context shows all three fields. The leap rule is
Gregorian: divisible by 4, except centuries, except multiples of 400. `is_leap_year` and
`days_in_month` expose it: 1600, 2000 and 2400 are leap; 1700, 1800, 1900, 2100 and 2200 are not.

| Call | Meaning |
|------|---------|
| `to_day_idx(start, date)` | calendar days from `start` to `date`; the start date is day 0, the next calendar day is day 1 |
| `to_date(start, day)` | the exact inverse |

Both take the production start date explicitly. There is no global start and no calendar object, so
two productions can coexist and the functions stay pure.

- `to_day_idx` is `InvalidArgument` for a date **before** the start: there are no negative day
  indices.
- `to_date` is `InvalidArgument` for an invalid day or a date after 9999-12-31 (computed in 64 bits,
  so day `2^31 - 1` is rejected, not wrapped).
- A day is one calendar day. Nothing here knows about time zones or daylight saving; a 23- or
  25-hour day is the boundary's concern (ADR 0002).

The arithmetic is the standard integer days-from-civil algorithm: shift the year to start on 1 March
so the leap day is the last day of the year, split into 400-year eras of 146097 days, and use
`(153 * month + 2) / 5` for the month offset. The unit tests pin the hand-computed cases (month ends,
28 and 29 February 2028, the 31 December to 1 January step, the 100- and 400-year rules, round trips
over whole years), and `DateRoundTrip.EveryDateFromYear1To9999InOrder` walks all 3,652,059 supported
dates with its own month table and leap rule. While developing the ticket the same dates were also
compared with Python's `datetime` ordinals, with no difference.

Hand-computed anchors, for the next reader (start `2028-01-01`, a leap year):

| Date | Day index | Date | Day index |
|------|----------:|------|----------:|
| 2028-01-31 | 30 | 2028-02-28 | 58 |
| 2028-02-29 | 59 | 2028-03-01 | 60 |
| 2028-12-31 | 365 | 2029-01-01 | 366 |

and `1970-01-01` to `2000-01-01` is 10957 days; `1600-01-01` to `2000-01-01` is 146097 (one full
Gregorian cycle); `0001-01-01` to `9999-12-31` is 3652058.

### The models use these types (M1-02)

The scene, actor, location, crew, equipment, production-calendar and lock models are built on
`DayRange` and `Interval`. The two minimal stand-ins that M1-03 to M1-07 used while the time model
did not exist, `DayInterval` and `MinuteWindow` (with their `normalize_*` and `check_minute_window`
helpers), are gone, and so are the to-do markers that tagged them. The helpers they had live on in
`time_model.hpp`:

| Was | Is |
|-----|----|
| `DayInterval{a, b}` | `DayRange::create(a, b)` |
| `MinuteWindow{a, b}` | `Interval::create(Minute{a}, Minute{b})`, or `make_interval(a, b, what, allow_empty)` for raw integers |
| `check_minute_window(w, what, allow_empty)` | `make_interval(a, b, what, allow_empty)` (same messages), `check_not_empty(interval, what)` |
| `normalize_day_intervals(v)` (a `Result`) | `normalize_day_ranges(v)` (total: nothing to reject) |
| `normalize_minute_windows(v)` (a `Result`) | `normalize_intervals(v)` (total) |
| `contains_day(vector<DayInterval>, day)` | `contains_day(vector<DayRange>, day)` |
| `window.contains(other)` | `interval.contains(other)`; false for an empty `other` |
| `kMinutesPerDay` in `minute_window.hpp` | `kMinutesPerDay` in `time_model.hpp` |

What changes for a caller: an invalid range **cannot be built** (no aggregate initialisation), so a
reversed, negative, past-midnight or midnight-crossing range is refused where it is created, with the
messages `make_interval` and `DayRange::create` give, and never reaches a model's `create()`. Those
models therefore no longer have an "invalid range" error of their own; they still refuse an
**empty** range where it makes no sense (a scene's date restrictions, working hours, a time lock).
An empty range is also "contained" by nothing. Because the helpers cannot fail, the `normalize_*`
functions return plain vectors.

## Day ranges (`DayRange`, `time_model.hpp`)

A `DayRange` is **half-open**: `[start, end)` covers `start` up to but not
including `end`. `[5, 8)` is days 5, 6, 7; the single day `d` is `[d, d + 1)`. A
set of dates is a list of such ranges. It is built with `DayRange::create`, which
rejects `start > end` and negative days, so every `DayRange` is valid.

`normalize_day_ranges` gives the canonical form: empty ranges dropped, sorted
by start, overlapping **and touching** ranges merged (`[1,3)` + `[3,5)` becomes
`[1,5)`).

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
problem-level validation ([problem-instance.md](problem-instance.md)).

### Date restrictions

- `permitted` **empty**: no restriction; every day is permitted.
- `permitted` set: only days inside one of its ranges.
- `prohibited`: days inside one of its ranges are never allowed, even if also
  permitted (**prohibited wins**).

`DateRestrictions::allows(day)` implements exactly this.

### Daylight window

`DaylightWindow{minutes_after_sunrise, minutes_before_sunset}`: the scene may
start no earlier than sunrise + the first offset and must end no later than
sunset - the second. Sunrise and sunset come from the production calendar
(`daylight_periods`, `ProductionCalendar::daylight_for_day`, see
[Sunrise and sunset](#sunrise-and-sunset)); this type only carries the rule.
Applying the rule is the `DaylightWindow` constraint (docs/specs/constraints.md).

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
| `name` | display name, free text, may be empty |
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

## Time-of-day windows (`Interval`, `time_model.hpp`)

An `Interval` is a span of minutes within **one day**, half-open like
`DayRange`: `[start, end)` covers `start` up to but not including `end`.
09:00 to 17:30 is `[540, 1050)`; a window that runs to midnight ends at 1440
(`[1320, 1440)` is 22:00 to midnight). Valid means `0 <= start <= end <= 1440`,
and `Interval::create` refuses anything else. Data that arrives as raw integers
(a JSON file, a schedule slot) goes through `make_interval(start, end, what,
allow_empty)`, which names the window in its message.

`normalize_intervals` gives the canonical form with the same rules as
`normalize_day_ranges` (empty dropped, sorted, overlapping **and touching**
windows merged). Both functions share one sort-and-merge step
(`range_merge.hpp`), so the merge rule exists in exactly one place.

### Decision: a window that crosses midnight is rejected, not split

A window with `end < start` (22:00 to 02:00 written as `[1320, 120)`) is
**rejected** with `InvalidArgument`, by `make_interval` at the boundary or by
`Interval::create`; the message says the window cannot cross midnight and to
split it into one window per day. It is not split automatically, and since no
`Interval` can hold it, no model ever sees one.

Why reject:

- A split needs a second window on the *next* day, and the engine cannot know
  that day is permitted or worked. Splitting silently would invent a permit or a
  shift the data never stated (errors.md rule 4: failures are never silent).
- It keeps every window attached to exactly one day, so lookups stay a single
  comparison on a day index and a minute range.
- An end of `0` is also rejected (it is before the start); write `1440` to mean
  "until midnight".

A caller who really means an overnight permit states both halves: `[1320, 1440)`
and `[0, 120)`. These are two windows on the same day, not one overnight shoot:
`[1380, 1500)` cannot be built, so it cannot be asked about.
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
5. Day ranges reuse `normalize_day_ranges`; `contains_day` does the
   binary search for availability and permitted dates.

## Crew and Equipment (`crew.hpp`, `equipment.hpp`)

**Stubs.** Release 2 backlog: the MVP scheduler ignores both. They hold and
validate data only; each header carries a comment saying so. There is no
`is_available()`, no capacity accounting and no constraint logic: what an empty
availability means, and how equipment capacity is consumed, are Release 2
decisions.

| Type | Fields | `create()` rejects |
|------|--------|--------------------|
| `Crew` | `external_id`, `availability` (normalized), `rate_card_ref` | empty id |
| `Equipment` | the same, plus `capacity` (default 1) | empty id; `capacity < 1` |

Both normalize availability with `normalize_day_ranges`, like `Actor` and
`Location`. An invalid availability range cannot be built (`DayRange::create`), so
there is nothing for `create()` to reject; the error context of the remaining
errors names the type and id (`crew C-1`).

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
| `daylight_periods` | optional list of `DaylightPeriod{days, daylight}`: sunrise and sunset for a day range (see "Sunrise and sunset") |

Queries: `is_working_day(day)`, `day_capacity_minutes(day)`,
`windows_for_day(day)`, `list_working_days(from, to)`, plus `weekday_of(day)`,
`meal_minutes_for_day(day)` and `daylight_for_day(day)`. Invalid days are never working days
(capacity 0, no windows).

### Which days work

A day works when it is **not** in `non_working_dates` **and** (it is an
exceptional working day **or** its weekday has hours). An exceptional day
overrides its weekday's hours. A day that is both non-working and exceptional is
a contradiction and is **rejected** by `create`, not resolved by a hidden
precedence rule.

### Capacity and meals

`day_capacity_minutes` = the day's hours, minus the meal breaks taken that day,
capped by `max_daily_working_minutes` when set. Overtime is not included.
Overtime is measured against capacity plus the meals taken that day, and a day may not run past
that plus `overtime_limit_minutes` (see [cost-model.md](cost-model.md#overtime-overtimehpp)).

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
3. **`list_working_days(from, to)` is half-open**, `[from, to)`, like `DayRange`.
   `from == to` is empty; a reversed or invalid range is `InvalidArgument`.
4. **No window crosses midnight.** Hours with end before start are rejected (the
   message says so), as are empty hours and times outside `0..1440`. Night shoots
   are out of scope for the MVP.
5. **Carried data.** `min_turnaround_minutes` and `buffers` are validated and stored
   for the scheduler and validator in later tickets; no calendar query uses them.
   `max_daily_working_minutes` does limit `day_capacity_minutes`.
   `overtime_limit_minutes` is used by `compute_day_overtime` (`overtime.hpp`, M4-09), which
   reads it as the most overtime a day may have; no calendar query uses it either.
6. **An empty configuration is valid** (no working days), because exceptional days
   alone can define a calendar.

### Sunrise and sunset

`daylight_periods` is a list of `DaylightPeriod{DayRange days, Interval daylight}`. `daylight` is
`[sunrise, sunset)` in minutes of the day, so `0 <= sunrise < sunset <= 1440` (a non-empty
`Interval`). The engine cannot compute the sun (no dates, no latitude; ADR 0002), so the boundary
supplies the table ([ADR 0019](../adr/0019-sunrise-and-sunset-are-day-range-periods-in-the-production-calendar.md)).

`daylight_for_day(day)` returns the interval of the period that covers `day`, or nothing when none
does or `day` is invalid. It does not depend on whether the company works that day. **Nothing means
"no data"**, not "light all day".

`create` rejects (`InvalidArgument`): a period with no days, a period whose sunrise is not before its
sunset, and two periods that share a day (the message names both ranges). Periods may be given in any
order and may touch; `daylight_periods()` returns them sorted by first day. The default is no
periods, so a calendar built without them behaves exactly as before.

Worked values (tests `ProductionCalendarDaylight.*`): periods `[0, 10)` with sunrise 06:00 and sunset
20:00, and `[10, 20)` with 06:30 and 19:30. Day 9 gives `[360, 1200)`; day 10 gives `[390, 1170)`;
day 19 gives `[390, 1170)`; day 20 gives nothing. `[0, 10)` and `[9, 12)` are rejected; `[0, 10)` and
`[10, 12)` are accepted.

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

## Money (`money.hpp`)

Every amount of money in the engine is a `Money`: a signed 64-bit count of **minor units** (cents,
paise, yen) plus a `Currency`. No floating point anywhere, and no amount without a currency.

| Type | Meaning |
|------|---------|
| `Currency` | an ISO 4217 code of three letters A-Z and its exponent (0, 2 or 3). Built with `Currency::create(code)` |
| `Money` | `minor_units()` (`int64`, may be negative) and `currency()`. `Money::zero(currency)` is the zero of one currency |
| `RoundingMode` | how `divide` rounds; `HalfUp` is the only mode |

| Call | Result |
|------|--------|
| `add(a, b)`, `subtract(a, b)` | `Result<Money>` |
| `negate(a)` | `Result<Money>` |
| `multiply(a, n)` | `Result<Money>`; `n` is an `int64` (a number of days, say) |
| `divide(a, n, mode)` | `Result<Money>`, rounded to a whole minor unit by `mode` |
| `compare(a, b)` | `Result<std::strong_ordering>` |
| `format_amount(a)` | `std::string`, for example `"1.00"`, `"100"`, `"0.001"` |

All of these are free functions, `noexcept`, and fail with `InvalidArgument` (errors.md).

### Choices to know about

1. **Overflow is an error, never a wrap.** `add`, `subtract`, `negate`, `multiply` and `divide`
   check every step against the int64 range. The one case of each that a naive check misses:
   `negate` of the minimum, `multiply` of the minimum by -1, `divide` of the minimum by -1. All
   are errors. A result of exactly the maximum or the minimum is fine.
2. **Mixed currencies are an error, even for zero.** `add`, `subtract` and `compare` fail with
   `InvalidArgument` when the currencies differ; there is no conversion and zero is not a
   wildcard. That is why there is no default-constructed `Money`: a zero has to say which
   currency it is a zero of. `multiply`, `divide` and `negate` take one amount and keep its
   currency.
3. **No operators for arithmetic.** `operator+` could not report overflow or a currency
   mismatch. `operator==` exists and is plain value equality: same amount **and** same currency,
   so `1 USD == 1 EUR` is simply false and never an error. There is deliberately no
   `operator<`: `compare` is the ordering, and it reports mixed currencies as an error.
4. **Rounding is half up, defined for negatives.** `divide` rounds to the nearest minor unit, and
   an exact tie goes toward **positive infinity**: `5 / 2 = 3`, `-5 / 2 = -2`, `-1 / 2 = 0`.
   That is half up in the arithmetic sense, **not** half away from zero (which would give -3
   and -1). An exact quotient is never changed, a divisor of 1 or -1 never rounds, and the
   sign of the divisor changes only the sign of the exact quotient (`5 / -2 = -2`,
   `-5 / -2 = 3`). Division by zero is an error. The rounding mode is a required argument so a
   caller always states it; more modes are added as enumerators at the end.
5. **Currencies: only exponents 0, 2 and 3.** `Currency::create` accepts the active ISO 4217
   currencies with 0 (for example JPY, KRW), 2 (USD, EUR, GBP, PKR) or 3 (KWD, BHD, OMR) minor-unit
   digits. A code that is well formed but not in the table (`ABC`), a test or no-currency code
   (`XXX`), funds and metals, and the exponent-4 currencies (`CLF`, `UYW`) are rejected,
   because guessing an exponent would misprice and misprint money with no error. Lower case is
   rejected, not normalised. A missing currency is one line in `money.cpp`.
6. **Formatting is exact and integer-only.** `format_amount` takes the digits of the absolute
   value as an unsigned integer (so the int64 minimum is exact) and places the point by the
   currency's exponent: 100, 1 and 0 minor units are `"1.00"`, `"0.01"`, `"0.00"` in USD,
   `"100"`, `"1"`, `"0"` in JPY and `"0.100"`, `"0.001"`, `"0.000"` in KWD. A negative amount
   has a leading `-`; zero never does. It prints no currency code, symbol or digit grouping:
   those are presentation, and the web client does them (`web/src/lib/money.ts`).
7. **Money is not parsed here.** The instance JSON does not carry money yet; when it does, its
   amounts are `amount_minor` integers plus a currency code, matching the API.

## TravelMatrix (`travel_matrix.hpp`)

Travel time and cost between locations. Built with
`TravelMatrix::create(location_count, currency)`, which covers `LocationIdx` 0..count-1 with
every pair **missing**; the caller then states pairs. The matrix has one currency for all its
costs, chosen when it is created.

| Type | Fields |
|------|--------|
| `TravelLeg` | `duration_minutes` (`>= 0`), `cost` (`Money`, `>= 0`, in the matrix's currency). No default: a cost always has a currency |
| `MissingPair` | `from`, `to` (`LocationIdx`) |

| Call | Meaning |
|------|---------|
| `currency()` | the one currency of every cost in the matrix |
| `set(from, to, leg)` | states one direction; replaces an earlier value of that pair only |
| `set_symmetric(a, b, leg)` | states `a->b` and `b->a` with the same leg |
| `leg(from, to)` | the stated leg; `NotFound` when the pair is missing |
| `has_leg(from, to)` | true when stated (always true for `from == to`) |
| `missing_pairs()` | every unstated ordered pair, sorted by `from` then `to` |
| `is_complete()` | no pair is missing |

### Choices to know about

1. **A missing pair is not zero.** Unstated travel is an error from `leg` (`NotFound`,
   context names the pair) and is listed by `missing_pairs()`. It never turns into
   free, instant travel (errors.md rule 4). A pair stated as `{0, 0}` is *stated*
   (two locations on one lot) and is not reported.
2. **Same-location travel is always `{0, 0}`.** It is never missing and never
   reported, and its zero cost is in the matrix's currency. Stating a non-zero leg from a
   location to itself is rejected; stating zero is accepted and changes nothing.
3. **Directional by default.** `set` states one direction. `set_symmetric` is a
   convenience for both; a later `set` may make one direction differ, and a later
   `set_symmetric` overwrites both.
4. **Mutators are all-or-nothing.** A rejected call (index outside
   `0..location_count-1`, negative duration or cost, a cost in another currency, non-zero self
   travel) leaves
   the matrix unchanged, including `set_symmetric`, which never writes one
   direction only.
5. **`missing_pairs()` order is deterministic**: row-major by `(from, to)`,
   independent of the order of `set` calls (ADR 0004).
6. **Dense storage**, `location_count` squared entries. Fine for the MVP's location
   counts; a sparse form is a later change behind the same interface.
7. **One currency per matrix.** A leg whose cost is in another currency is rejected with
   `InvalidArgument`, never converted, so costs along a route can be added without a currency
   check (`travel_closure` keeps the currency of its input). This replaces the earlier
   placeholder `Money = std::int64_t`.
