# 0018. Schedule moves are Relocate and Swap, each with an exact inverse that apply_move returns

- **Status:** Proposed
- **Date:** 2026-12-04
- **Tickets:** none recorded in the code (to be filled in)

## Context

The optimizer will search by changing a schedule a little at a time and pricing the change. Delta
evaluation (priced per affected day, not per schedule) needs three things from a move: a precise
description of what changes, the list of days it touches, and a cheap way to take it back when the
new schedule is worse.

`Schedule` is a container (ADR 0003, 0010). It keeps a reverse index right and refuses nothing
else: it does not check time order, overlap, the calendar, locks or hard constraints. The same
rules apply here: the engine returns `Result`/`Status` and never throws, results are deterministic,
and a schedule the engine returns must pass the validator (ADR 0008).

## Decision

- **There are two moves,** a `std::variant<Relocate, Swap>`:
  - `Relocate{scene, to_day, to_position}` takes a scene out and puts it on `to_day` at
    `to_position`, counted among that day's slots after the scene has left (the reading of
    `Schedule::move_scene`).
  - `Swap{a, b}` puts `a` in the place of `b` and `b` in the place of `a`, on one day or two.
  - In both, a slot keeps its own times and lock flag.
- **`apply_move(schedule, move)` returns the exact inverse.** Applying the move and then the
  inverse leaves a schedule equal to the original: days, slots, order, lock flags, hash and reverse
  index. `undo_move(schedule, inverse)` applies it.
- **All-or-nothing.** Every check runs before any change; on an error the schedule is unchanged.
  `InvalidArgument` for a day or position outside the schedule, a scene outside the universe or a
  swap of a scene with itself; `NotFound` for a scene that is not placed.
- **A move to the place a scene already has succeeds and changes nothing.**
- **`affected_days(schedule, move)` returns the days the move changes,** sorted, without
  duplicates (one or two), for the schedule as it is now. Nothing is changed.
- **A move does not decide legality.** It does not check time order, overlap, the calendar, locks or
  hard constraints. The caller checks legality and reports it apart from any cost. A locked slot
  can be moved, and times are not adjusted.

The details and worked examples are in [schedule-moves.md](../specs/schedule-moves.md).

## Alternatives considered

- **Only remove and add.** A relocate is a remove then an add, and a swap is two of each. The
  caller would have to compute each inverse and keep the order of positions right, which is where
  the off-by-one mistakes are. One call that returns the inverse puts that care in one place.
- **Copy the schedule and restore the copy on rejection.** Correct, but it costs a copy of every
  day per candidate move. An inverse costs only the days the move touched.
- **A journal of the container's low-level edits.** More general, but it adds a second history to
  keep right, and the two moves are all the search needs now.
- **Check legality inside the move.** It would put calendar, lock and constraint knowledge in the
  container's neighbour and turn a cheap reorder into a validation. It would also duplicate the
  validator, which is deliberately independent (ADR 0008).
- **More move types** (moving a block of scenes, reversing a day). Not needed yet; each would need
  its own exact inverse and its own tests.

## Consequences

### Benefits

- A search can try a move, price it, and take it back exactly, with a test that proves the property
  over thousands of seeded random moves, including the hash.
- `affected_days` tells delta evaluation which days to re-price.
- Moves are deterministic and report every bad input as an error instead of changing the schedule.

### Trade-offs we accept

- **A move can produce an illegal schedule.** Out-of-order times and overlaps are possible
  (swapping slots between days keeps each slot's times), and a locked slot can be moved. Callers
  must check legality; a schedule is returned by the engine only after the validator accepts it.
- **An inverse is valid only for the state right after its move,** not for any later state.
- **Relocated and swapped slots keep their times.** Changing a slot's times is a separate
  operation (schedule.md, choice 3).
- Revisit if the search needs a neighbourhood the two moves cannot express.
