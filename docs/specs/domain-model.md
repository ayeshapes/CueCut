# Domain model: scenes and actors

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
