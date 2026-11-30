# Schedule representation (`schedule.hpp`)

A schedule is a vector of days; a day is a vector of slots (ADR 0003).

| Type | Fields |
|------|--------|
| `Slot` | `scene` (`SceneIdx`), `start_minute`, `end_minute` (minutes since midnight, half-open, `0 <= start < end <= 1440`), `locked` |
| `ShootingDay` | `slots`, in running order |
| `ScenePosition` | `day` (`DayIdx`), `position` (0-based in that day) |
| `Schedule` | the days (position = `DayIdx`) plus a reverse index scene -> `ScenePosition` |

`Schedule::create(day_count, scene_count)` fixes the universe: days `0..day_count-1` and scenes
`0..scene_count-1`, none placed. Both counts come from the scheduling problem.

## Operations

| Call | Meaning |
|------|---------|
| `add_scene(day, position, slot)` | insert so the slot ends up at `position` (`0..slots in day`); later slots shift down |
| `remove_scene(scene)` | remove and return the `Slot`; later slots shift up |
| `move_scene(scene, day, position)` | move the slot unchanged (same times and lock flag); `position` counts the target day **after** the scene has left (`0..n`, n = target slots without this scene) |
| `day_of`, `position_of`, `locate`, `is_scheduled` | reverse-index lookups, `nullopt`/false when not placed |
| `slots_of(day)` | the day's slots; `has_day(day)` checks first |
| `days()`, `day_count()`, `scene_count()`, `total_scenes()` | whole-schedule access |
| `check_consistency()` | verifies the invariants below (tests, rebuilt data) |
| `hash()`, `operator==`, `std::hash<Schedule>` | identity |

## Invariants

1. **A scene is in at most one place.** `add_scene` returns `AlreadyExists` for a scene that is
   already placed, on any day. `move_scene` is the way to change a placement.
2. **The reverse index is always right.** Every mutator updates the index entries of the slots
   whose position changed (the tail of each affected day), so lookups never scan.
3. **Mutators are all-or-nothing.** Every check runs before any change; a rejected call leaves
   the schedule exactly as it was, including a rejected `move_scene` (the scene stays put).
4. `total_scenes()` is the number of placed scenes.

## Errors

| Situation | Code |
|-----------|------|
| negative count in `create`; day, position or scene out of range; times not a non-empty span within one day | `InvalidArgument` |
| `add_scene` of a scene that is already placed | `AlreadyExists` |
| `remove_scene` / `move_scene` of a scene that is not placed | `NotFound` |
| `slots_of` with a day outside the schedule | terminates (errors.md rule 6, like `Graph::successors`) |
| `check_consistency` finding a broken invariant | `Internal` |

Lookups (`day_of`, `locate`, ...) treat a scene index outside `0..scene_count-1` as "not placed"
instead of an error, as `TravelMatrix::has_leg` does for an invalid index.

## Equality and hash

- **Identity is the placements**: same number of days, same slots in the same order, same
  fields (scene, both times, locked). The reverse index and `scene_count` are derived and do
  not take part (ADR 0003: the lookup is not part of the schedule's identity). So a schedule
  built by any history of adds, removes and moves equals one built directly.
- **`hash()` is stable**: FNV-1a over the day count and, per day, the slot count and each slot's
  four fields, as fixed-width little-endian 32-bit values. It does not depend on platform,
  compiler or run, unlike `std::hash` on integers, so it is safe as a reproducible key
  (ADR 0004). `std::hash<Schedule>` forwards to it. A test pins two values, computed
  independently of the C++.

## Choices to know about

1. **The container does not police scheduling rules.** It does not check that slots in a day
   are sorted by time or do not overlap (ADR 0003 says "ordered by start time"; the caller owns
   that), that a scene fits its day, or that **locks are honoured**: a locked slot can still be
   moved or removed here. The flag is data; the validator and the neighbourhood moves enforce it.
2. **Dense vector, not `unordered_map`.** ADR 0003 sketches a hash map for the lookup. Scene
   indices are dense (`SceneIdx`), so a vector indexed by scene is smaller, faster and has no
   iteration-order hazard (ADR 0004). Copying a `Schedule` copies the day vectors and one index
   vector. The decision and its trade-offs are ADR 0010.
3. **`move_scene` keeps the times.** Moving to a day with different working hours may call for
   new times; changing a slot's times is a separate operation for a later ticket (remove and add
   does it today).
4. **Updates cost O(slots in the affected days)** (the tail is re-indexed), fine at tens of
   scenes per day.
5. **`slots_of` returns a reference, not a `Result`.** A `Result<span>` temporary dangles in a
   range-for (`for (auto& s : sched.slots_of(d).value())`), so a day outside the schedule is a
   contract violation instead; use `has_day` when the day is untrusted.
6. **`check_consistency()` is tested by breaking a schedule on purpose.** No public call can
   corrupt a schedule, so `Schedule` declares `friend struct ScheduleTestAccess`, which only
   `tests/engine/schedule_test.cpp` defines. It is `noexcept` like every engine function
   (errors.md rule 1).
