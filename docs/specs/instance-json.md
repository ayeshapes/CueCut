# Instance JSON, schema v0 draft (`instance_json.hpp`)

The JSON form of a [ProblemInstance](problem-instance.md). The wire schema is
`Instance` in [api-v0-draft.yaml](api-v0-draft.yaml); why it looks like this is
[ADR 0006](../adr/0006-instance-json-follows-the-engine.md). Draft: it may change
without a version bump until v0 is accepted.

| Call | Meaning |
|------|---------|
| `load_instance_json(text)` | `Result<ProblemInstance>` |
| `dump_instance_json(instance)` | `Result<std::string>`, canonical form |

## Rules

- Every number is a 32-bit integer. `60.0`, `true` and `"60"` are not.
- Days are day indices from 0. Ranges are half-open (`start_day < end_day`) and
  time windows are half-open minutes (`0 <= start_minute < end_minute <= 1440`).
  Empty or reversed ranges are rejected.
- Entities refer to each other by `id`. Array position is the engine index. Ids
  are unique within `scenes`, within `actors` and within `locations`. A
  dependency may name a later scene.
- Unknown fields, duplicate keys and `null` are errors.
- An optional field that is absent takes the default below.

## Document

Required: `day_count` (0..36600), `production_calendar`, `scenes`, `actors`,
`locations`.

### `production_calendar`

| Field | Required | Default | Content |
|-------|:--------:|---------|---------|
| `day_zero_weekday` | yes | | `MONDAY` .. `SUNDAY` |
| `weekly_hours` | | empty: no weekday is worked | `{weekday, start_minute, end_minute}` |
| `non_working_dates` | | empty | `{start_day, end_day}` |
| `exceptional_working_days` | | empty | `{day, start_minute, end_minute}` |
| `meal_breaks` | | empty | `{earliest_start_minute, latest_start_minute, length_minutes}`, all required |
| `max_daily_working_minutes` | | no cap | 1..1440 |
| `overtime_limit_minutes` | | 0 | 0..1440 |
| `min_turnaround_minutes` | | 0: no minimum rest | 0..1440 |
| `buffers` | | both 0 | `{setup_minutes, transition_minutes}`, each optional, 0 |
| `daylight_periods` | | empty: no sunrise or sunset data | `{start_day, end_day, sunrise_minute, sunset_minute}`, all required; see below |

`daylight_periods` gives sunrise and sunset for a range of days, so that a scene's or location's
`daylight` rule has something to apply to ([ADR 0019](../adr/0019-sunrise-and-sunset-are-day-range-periods-in-the-production-calendar.md)).
Each entry is a day range (`0 <= start_day < end_day`, half-open) and the time of the light in
minutes of the day, `0 <= sunrise_minute < sunset_minute <= 1440`. Entries may be in any order and
may touch (`[0, 10)` then `[10, 20)`); **two entries sharing a day are an error**. A day that no
entry covers has no daylight data, which is not the same as a day with light all day. `[]` and an
absent field are the same; the name differs from the `daylight` rule of scenes and locations on purpose.

### `scenes[]`

| Field | Required | Default | Content |
|-------|:--------:|---------|---------|
| `id` | yes | | not empty |
| `location_id` | yes | | a location id |
| `actor_ids` | yes | | actor ids, may be empty |
| `page_eighths` | yes | | `>= 0` |
| `interior_exterior` | yes | | `INTERIOR`, `EXTERIOR` |
| `day_night` | yes | | `DAY`, `NIGHT` |
| `duration_minutes` | yes | | `> 0` |
| `priority` | yes | | any integer |
| `description` | | `""` | |
| `date_restrictions` | | none: any day | `{permitted, prohibited}`, day ranges, each optional |
| `daylight` | | no daylight rule | `{minutes_after_sunrise, minutes_before_sunset}`, each optional, 0 |
| `special_requirements` | | empty | non-empty strings |
| `dependencies` | | empty | ids of scenes to shoot first |

`daylight: {}` is a rule (offsets 0), not the same as no `daylight`.

### `actors[]`

| Field | Required | Default | Content |
|-------|:--------:|---------|---------|
| `id` | yes | | not empty |
| `availability` | yes | | day ranges; `[]` = never |
| `name` | | `""` | |
| `contract_start_day`, `contract_stop_day` | | open on that side | both inclusive |
| `rate_card_ref` | | `""`: unresolved | |
| `drop_and_pickup` | | not allowed, no fee | `{allowed, pickup_fee_ref}`, each optional (`false`, `""`) |

### `locations[]`

| Field | Required | Default | Content |
|-------|:--------:|---------|---------|
| `id` | yes | | not empty |
| `availability` | yes | | day ranges; `[]` = never |
| `name`, `address`, `rate_card_ref` | | `""` | |
| `permit` | | unrestricted | `{permitted_dates, time_windows}`, each optional, empty = unrestricted |
| `setup_minutes` | | not stated (differs from 0) | 0..1440 |
| `daylight` | | no daylight rule | as for scenes |

## API-only fields

The loader accepts these so that an API response, or the mock sample, loads as it
is. They are **not kept**: a dump never contains them.

| Field | Loader |
|-------|--------|
| `calendar` | must be `{start_date, time_zone}`, both strings. Dates are not checked against `day_zero_weekday`: the engine knows no dates (ADR 0002) |
| `shooting_days` | if present: one entry per day, `day` equal to its position, `working` and hours exactly as `production_calendar` gives them. `date` is not checked |
| `$comment` | ignored (top level only) |

## Canonical dump

Keys sorted, two-space indent, trailing newline. Optional fields at their default
are left out (so an instance with no daylight data dumps without `daylight_periods`, exactly as
before the field existed). Normalized lists (availability, permit, calendar) come out sorted
and merged; `daylight_periods` comes out sorted by `start_day` but is not merged; scene lists keep their order. Loading a dump gives an equal instance.

Not carried, because `ProblemInstance` does not hold it: travel matrix, crew,
equipment, constraints and locks.

## Errors

The first error found is returned. The context is `instance JSON: <path>`, with
the offending id where there is one.

| Code | When | Example context |
|------|------|-----------------|
| `InvalidArgument` | not JSON, duplicate key, unknown or missing field, wrong type, bad value | `instance JSON: scenes[0].priority` |
| `NotFound` | unknown id | `instance JSON: scenes[0].actor_ids[1]: 'A-9'` |
| `AlreadyExists` | repeated id | `instance JSON: actors[1].id: 'A-1'` |

Errors from `Actor`, `Location` and `ProductionCalendar` keep their code and are
prefixed with the path (`instance JSON: actors[0]: actor A-1: ...`). Errors from
`Scene::validate` and the problem-level checks, including `Infeasible`, are
passed on unchanged and name the scene by id.

A duplicate key is reported by name only, without its path.

`dump_instance_json` fails for an instance that could not be loaded back:
`day_count` over 36600 or a non-UTF-8 string (`InvalidArgument`), or repeated ids
(`AlreadyExists`).

## Sample fixture

`tests/fixtures/sample.json` is the sample production that the engine tests and the mock API both
use (see `tests/fixtures/README.md`), with three broken siblings. This format carries no locks, so
the sample's locked scene (S05) is a scene whose `date_restrictions.permitted` is a single day,
the day the mock schedule locks it. Carrying real locks (`LockSpec`) in the instance JSON is not
part of this draft.

`tests/fixtures/instance/daylight.json` is the fixture for `daylight_periods`; it is in canonical form,
so a dump of it must be the same bytes. It is separate from `sample.json` on purpose: that file is
copied byte for byte into the mock and does not carry the field.

Tests: `tests/engine/instance_json_test.cpp`, `tests/engine/sample_fixture_test.cpp`, fixtures
`tests/fixtures/instance/full.json`, `tests/fixtures/instance/daylight.json` and
`tests/fixtures/sample*.json`.
