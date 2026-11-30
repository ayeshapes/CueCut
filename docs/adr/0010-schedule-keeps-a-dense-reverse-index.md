# 0010. A schedule keeps a dense reverse index and does not police scheduling rules

- **Status:** Accepted
- **Date:** 2026-11-29
- **Tickets:** M1-14
- **Amends:** [0003](0003-schedules-are-day-indexed-vectors.md)

## Context

ADR 0003 chose day-indexed vectors and sketched a `std::unordered_map<SceneId, SlotRef>`
"built when needed" for finding a scene. The M1-14 implementation differs in four ways that
the ADR does not record: the types are named `ShootingDay` and `Slot`; the lookup is stored in
the `Schedule` and kept current by every mutator; the lookup is a vector, not a map; and the
container does not keep a day's slots sorted by start time. Hard constraints and ADR 0004
(deterministic results) push on all four.

## Decision

- `Schedule` holds `std::vector<ShootingDay>` (position = `DayIdx`) and a
  `std::vector<ScenePosition>` indexed by `SceneIdx` (day and position, invalid day = not
  placed). Every mutator updates the index entries of the slots whose position changed.
  `day_of`, `position_of`, `remove_scene` and `move_scene` do not scan.
- The index is derived data. Equality and `hash()` look at the days only.
- A scene is in at most one slot; `add_scene` returns `AlreadyExists` otherwise.
- The container does not check that a day's slots are sorted or non-overlapping, that a scene
  fits its day, or that locks are honoured. The validator and the neighbourhood moves enforce
  those. "Ordered by start time" in ADR 0003 is the caller's responsibility.

## Alternatives considered

- **`unordered_map<SceneId, SlotRef>` built when needed** (ADR 0003). Rejected: scene indices
  are dense, so a vector is smaller and faster, and it has no iteration-order hazard (ADR 0004).
- **No stored index; scan the days.** Rejected: `move_scene` and `day_of` sit in the optimizer's
  inner loop.
- **Enforce sorting, overlap and locks in the container.** Rejected: those rules belong to
  the validator, which must stay independent of the search (ADR 0008), and a container that
  refuses intermediate states would block moves that pass through them.

## Consequences

### Benefits

- Lookups are O(1) and cannot go stale; copies are a few vector copies.
- Equality and the hash are a function of the placements only, so any history of edits that
  reaches the same placements gives the same schedule.

### Trade-offs we accept

- Inserting or removing re-indexes the tail of the affected day, O(slots in the day).
  Revisit with benchmark data if days grow to hundreds of slots (as in ADR 0003).
- Copying a schedule also copies the index, one `ScenePosition` per scene.
- A schedule from this class can still be infeasible; only the validator says if it is feasible.
