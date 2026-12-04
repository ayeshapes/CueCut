# Schedule moves (`schedule_move.hpp`)

Neighbourhood moves on a `Schedule`: the moves that delta evaluation prices. There are two,
`Relocate` and `Swap`, and each has an exact inverse that `apply_move` returns. The decision is
[ADR 0018](../adr/0018-moves-are-relocate-and-swap-each-with-an-exact-inverse.md). The container
they work on is described in [schedule.md](schedule.md).

## The moves

`Move` is `std::variant<Relocate, Swap>`. Both types compare by value (`==`).

| Move | Fields | Meaning |
|------|--------|---------|
| `Relocate` | `scene`, `to_day`, `to_position` | take `scene` out of its place and put it on `to_day` so that it ends up at `to_position` among that day's slots **as they are after the scene has left** |
| `Swap` | `a`, `b` | `a` takes the day and position of `b`, and `b` takes those of `a` |

### Relocate

- `to_position` is read the same way as in `Schedule::move_scene`: `0..n`, where `n` is the number
  of slots on `to_day` **without** the scene. If the scene is already on `to_day`, `n` is that day's
  slot count minus one.
- The slot keeps its times and its lock flag.
- Relocating a scene to the place it already has succeeds and changes nothing.

### Swap

- Works on one day or on two.
- Each slot **keeps its own times and lock flag**; only the scene's place in the schedule changes
  hands. (The slot of `a` moves to the place of `b` with `a`'s times, and the other way round.)
- `Swap{a, b}` and `Swap{b, a}` give equal schedules.

### Legality is not decided here

Both moves only reorder what the `Schedule` already holds. Whether the result is **legal** (time
order, no overlap, the calendar, locks, hard constraints) is not decided by the move. Legality is
the caller's check, reported apart from any cost (the validator,
[validator.md](validator.md)). Two consequences visible in the tests:

- A locked slot **can be moved**: swapping scene 2 with the locked scene 7 succeeds. The flag only
  travels with its slot.
- Times are not adjusted. After that swap, day 2 holds scene 7 (start 60) at position 0 and scene 2
  (start 0) at position 1: the slots are out of time order, and the move does not mind.

## `apply_move` and its exact inverse

```
apply_move(schedule, move) -> Result<Move>
```

Applies `move` and returns its **inverse**, a `Move` that undoes it.

- **All-or-nothing.** On an error the schedule is unchanged.
- **The inverse is exact.** Apply a move, then apply its inverse, and the schedule is equal to the
  original: same days, same slots in the same order, same lock flags, same `hash()`, same reverse
  index (`check_consistency()` passes).
- The inverse is valid for the schedule's state **right after** the move. It is not a general
  "undo anything".
- For a `Relocate` the inverse is a `Relocate` of the same scene back to the day and position it had.
  Worked example below.

Tests prove the property over 5,000 seeded random moves (apply, check the new place, undo, compare
to a copy taken before, compare `hash()`), and again that the same seed gives the same walk. The
random moves use `mt19937_64` and plain modulo, never `std::*_distribution`, so the sequence is the
same on every platform (ADR 0004).

### `undo_move`

```
undo_move(schedule, inverse) -> Status
```

`undo_move` applies `inverse`, a value returned by `apply_move` for the schedule's current state.
It is `apply_move` with the resulting move dropped, so it has the same errors and the same
all-or-nothing behaviour. It returns `Status{}` (ok) or the error status.

## `affected_days`

```
affected_days(schedule, move) -> Result<std::vector<DayIdx>>
```

The days whose slots the move changes, **for the schedule as it is now**: sorted by day index, no
duplicates, so one or two days. Nothing is changed.

| Move | Affected days |
|------|---------------|
| `Relocate` | the scene's current day and `to_day` (one day if they are the same) |
| `Swap` | the day of `a` and the day of `b` (one day if they are the same) |

The scenes the move touches are the ones it names. Errors are those of `apply_move` for the scenes.

## Errors

| Situation | Code |
|-----------|------|
| a day or position outside the schedule | `InvalidArgument` |
| a scene outside the universe (`0..scene_count-1`) | `InvalidArgument` |
| a swap of a scene with itself | `InvalidArgument` |
| a scene of the move is not placed | `NotFound` |

On any error `apply_move` leaves the schedule unchanged. `affected_days` returns the same errors
for the scenes and for a `to_day` outside the schedule.

## Worked examples

All from `tests/engine/schedule_move_test.cpp`. The sample schedule has 5 days and 12 scenes; scene
`i` is on day `i % 5` at position `i / 5`:

| Day | Scenes in order |
|-----|-----------------|
| 0 | 0, 5, 10 |
| 1 | 1, 6, 11 |
| 2 | 2, 7 |
| 3 | 3, 8 |
| 4 | 4, 9 |

Each slot starts at `60 * (i / 5)` and lasts 50 minutes. Scene 7 is the one locked slot.

| Move | Result | Inverse returned |
|------|--------|------------------|
| `Relocate{5, day 2, 1}` | day 0 = `0, 10`; day 2 = `2, 5, 7` | `Relocate{5, day 0, 1}` |
| `Relocate{0, day 0, 2}` | day 0 = `5, 10, 0` (position 2 counts the day without scene 0: `5, 10`) | |
| `Relocate{6, day 1, 1}` | no change (scene 6 is already there) | |
| `Swap{5, 8}` | day 0 = `0, 8, 10`; day 3 = `3, 5` (day 0 position 1 and day 3 position 1 trade) | |
| `Swap{0, 10}` | day 0 = `10, 5, 0` | |
| `Swap{10, 0}` | the same schedule as `Swap{0, 10}` | |
| `Swap{2, 7}` | scene 7 at day 2 position 0 with start 60 and still locked; scene 2 at position 1 with start 0 and not locked | |

Errors, each leaving the schedule equal to a copy taken before:

| Move | Why |
|------|-----|
| `Relocate{0, day 9, 0}` | no day 9 |
| `Relocate{0, day 1, 9}` | day 1 has 3 slots, so positions are `0..3` |
| `Swap{3, 3}` | a scene with itself |
| `Swap{3, 99}` | scene 99 is outside the universe |
| `Relocate{1, day 0, 0}` or `Swap{0, 1}` on a schedule where only scene 0 is placed | scene 1 is not placed (`NotFound`) |

`affected_days`:

| Move | Result |
|------|--------|
| `Relocate{5, day 2, 0}` | days 0 and 2 |
| `Relocate{5, day 0, 0}` | day 0 only |
| `Swap{8, 1}` | days 1 and 3 (sorted, though `a` is on day 3) |
| `Relocate{5, day 9, 0}` | error |

## Choices to know about

1. **Two moves, not more.** Larger neighbourhoods (moving a block of scenes, reversing a day) are not
   defined here. Each would need its own inverse.
2. **The moves do not price anything.** Pricing the moves is delta evaluation's job, which uses
   `affected_days` to know what to re-price.
3. **Locks are data.** The moves neither honour nor check them; see schedule.md, choice 1.

Tests: `tests/engine/schedule_move_test.cpp`.
