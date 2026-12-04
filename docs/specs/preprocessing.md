# Preprocessing (`preprocess.hpp`)

Turns a problem, its travel matrix and its compiled locks into what the generator needs:
a dependency order, the days each scene can really be shot on, the travel closure, and scene
clusters. Pure and deterministic: the same input gives the same output (ADR 0004).

```
Result<Preprocessed> preprocess(const ProblemInstance&, const TravelMatrix&, const CompiledLocks&)
```

`ProblemInstance` carries no travel matrix, so the caller passes one over the problem's locations
(same count, else `InvalidArgument`). An empty `CompiledLocks{}` means no locks.

| `Preprocessed` | Meaning |
|----------------|---------|
| `order()` | every scene, dependencies first (`Graph::topological_sort`, Kahn, smallest scene first among those that can come next) |
| `schedulable_days(scene)` | `day_count` bits; bit `d` = the scene can be shot on day `d`. Never empty |
| `travel()` | `travel_closure` of the matrix given (shortest-paths.md); a pair with no route stays missing |
| `cluster(scene)`, `cluster_count()` | cluster id `0..cluster_count-1` per scene |

`schedulable_days` and `cluster` with a scene outside the problem terminate (errors.md rule 6).

## Schedulable days

`ProblemInstance::domain` applies only the scene's date restrictions and its actors' availability
(problem-instance.md). Preprocessing narrows it further. A day is schedulable when **all** hold:

| # | Factor | Day `d` stays when | Reason named when it empties the scene |
|--:|--------|--------------------|-----------------------------------------|
| 1 | Domain | in `ProblemInstance::domain` (scene date restrictions, actor availability) | cannot empty: `create` rejects it |
| 2 | Locked day | `locks.fixed` has a pin for the scene with a day, and `d` is that day | `locked day D (lock 'tag') is not in the domain (date restrictions or actor availability)` |
| 3 | Calendar | `ProductionCalendar::is_working_day(d)` | `calendar working days` |
| 4 | Contract | `is_within_contract(d)` for **every** actor of the scene (start and stop inclusive) | `contract window of actor <id>` |
| 5 | Location availability | the scene's location `is_available(d)` | `availability of location <id>` |
| 6 | Permit dates | the location's `permitted_dates` is empty, or contains `d` | `permit dates of location <id>` |
| 7 | Daylight | see below | `daylight window` |

### Daylight

Applies to a day only when the scene has a `DaylightWindow` or its location has one, **and** the
calendar has daylight data for the day. Let `[sunrise, sunset)` be `daylight_for_day(d)`. Each
rule `{after, before}` allows `[sunrise + after, sunset - before)`; when both rules exist the
allowed window is their intersection. The day stays when
`allowed_end - allowed_start >= duration_minutes`: a scene exactly as long as the window **fits**,
one minute longer does not. Arithmetic is in 64-bit integer minutes.

No rule, or no daylight data for the day: no narrowing. Preprocessing is a *necessary-condition*
filter: it removes only a day it can prove unusable, and never guesses.

### Not applied (left to the generator and the validator)

Working hours and meal breaks against the scene length, permit **time windows**, the calendar's
daily cap, `open` pins (a window or position without a day), `extra` rules (`DayOnly`,
`DayLocation`, `ActorWorks`), turnaround, and dependency order against the days. A day in
`schedulable_days` is still not a promise; every hard constraint is checked again by the
validator.

## Empty schedulable domain

The factors are applied in the order of the table. A scene whose days become empty makes the call
return `Infeasible` (`scene has no schedulable day`). The **context names every such scene**, by
external id, in scene order, each with the **first factor in that order that emptied it**:

```
INFEASIBLE: scene has no schedulable day (preprocess: S-1: calendar working days; S-3: daylight window)
```

- The order only decides which factor is named when several would each empty the scene alone
  (e.g. a contract and a location both exclude every day: the contract is named, because it comes
  first). It never changes whether the scene is infeasible.
- For a locked scene the lock is applied right after the domain, so the factor that empties it is
  the one that removes the locked day, and the reason says so:
  `S-1: locked day 5 (lock 'L-A') is excluded by calendar working days`. A lock with an empty tag
  omits the `(lock '...')` part.
- At most 20 scenes are named; the rest are counted: `(+3 more)`.

`Status` carries only text, so this is the data a later conflict explanation can parse; a
structured form is an open question (below).

## Clusters

Two scenes are linked when they share a location or share an actor. A **cluster** is a connected
component of that relation, so scenes linked through other scenes are in one cluster (S-0 and S-2
share an actor, S-2 and S-5 share a location: one cluster of three). The graph is an undirected
`Graph` (each link is two edges) and the components are found by `Graph::bfs`. The scenes of one
location or actor are chained in scene order, which links the same scenes as a clique with far
fewer edges.

Numbering is deterministic: clusters are numbered `0, 1, ...` in order of their **smallest
scene**. A scene that shares nothing is a cluster of its own. A production where one actor is in
most scenes therefore gives few, large clusters; that is the definition, not a defect.

## Choices to know about

1. **The travel matrix is a parameter.** Nothing in `ProblemInstance` carries one.
2. **Factor order is fixed** and is documented above; only reporting depends on it.
3. **A day without daylight data is not excluded** even when a rule exists (necessary-condition
   filter).
4. **Checks run in this order:** matrix size, pins, travel closure, dependency cycle, empty
   domains. Argument errors therefore come before `Infeasible`.
5. **A pin without a day** is ignored (it fixes nothing); a pin naming a scene or day the problem
   does not have, or two fixed pins on one scene, is `InvalidArgument`.
6. **`CompiledLocks::is_locked` is not used**; `fixed` is read directly, so this step does not
   depend on the lock compiler's implementation (see Open questions in the change notes).

## Tests

`tests/engine/preprocess_test.cpp`: hand-built examples for every factor (each expected day set
worked out in a comment, boundaries at the contract ends, the location availability end, the
permit dates and the daylight window length); an empty-domain case per factor naming scene and
reason; several empty scenes listed in scene order; the fixed factor order; lock cases; clusters
(shared location, shared actor, transitive, numbering); the travel closure; bad pins; identical
output for identical input; and a 300-seed randomized comparison with an independent per-day
oracle in which both feasible and infeasible outcomes occur.
