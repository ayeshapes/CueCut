# 0003. Schedules are stored as day-indexed vectors

- **Status:** Accepted; the scene lookup and the type names are amended by [0010](0010-schedule-keeps-a-dense-reverse-index.md)
- **Date:** 2026-11-22
- **Tickets:** M0-01

## Context

The optimizer builds and mutates many candidate schedules: it moves scenes
between days, reorders within a day and checks conflicts (actor holds,
location availability, company moves). Typical sizes are tens of scenes per
day and a few hundred days. The project prefers vectors and hash maps and
forbids custom data structures unless a ticket asks for one.

## Decision

- A schedule is a `std::vector<ShootDay>` whose position is the day index
  from ADR 0002. Days with no work are empty entries.
- A `ShootDay` holds a `std::vector<SceneSlot>` ordered by start time.
- Finding a scene by id uses a `std::unordered_map<SceneId, SlotRef>` built
  when needed, not stored in the schedule's identity. Code must never
  iterate that map to produce a result (see ADR 0004).
- Code refers to scenes by id or by `(day index, position)`, not by pointers
  or iterators held across a mutation.
- Candidate evaluation copies a schedule or a single day (a vector copy).

## Alternatives considered

- **`std::list` of scenes with iterators.** Rejected: scattered memory and slow
  scans. Conflict checks scan a whole day, and the O(1) splice does not pay off at tens of items.
- **One global ordered list with day markers.** Rejected: finding a day is a
  linear walk, and the day index is no longer the position.
- **Ordered map keyed by time point, or an interval tree.** Rejected for now:
  more allocation and complexity than the sizes need, and an interval tree is
  a custom structure the project does not allow without a ticket.

## Consequences

### Benefits

- Contiguous memory, fast scans, cheap copies for candidate evaluation.
- Iteration order is fixed, which supports deterministic results.
- The day index is the vector position, so no lookup is needed.

### Trade-offs we accept

- Inserting or erasing inside a day shifts elements (O(n) in the day size).
  Accepted while days hold tens of scenes. Revisit with Google Benchmark
  data if typical days grow to hundreds.
- A move invalidates references into the vectors, so the id-to-slot map is
  rebuilt or patched after edits.
- The vector is sized to the whole horizon, including empty days.
