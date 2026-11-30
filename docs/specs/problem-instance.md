# Problem instance (`problem_instance.hpp`)

One validated, read-only scheduling problem. Built with
`ProblemInstance::create(ProblemInstance::Spec)`.

| Field | Meaning |
|-------|---------|
| `scenes`, `actors`, `locations` | position in the vector is the `SceneIdx` / `ActorIdx` / `LocationIdx` |
| `calendar` | the `ProductionCalendar`, carried for the scheduler and validator |
| `day_count` | the horizon: days `0..day_count-1`. The calendar has no end, so it is stated here |

Queries: `day_count()`, `scene_count()`, `scenes()`, `actors()`, `locations()`,
`calendar()`, `domain(scene)`. There are no mutators. `domain` with a scene
outside the instance terminates (errors.md rule 6).

## Feasible-day domains

`domain(scene)` is a `DynamicBitset` of `day_count` bits. Bit `d` is set when
both hold:

1. the scene's `DateRestrictions` allow day `d` (prohibited wins over
   permitted; no permitted ranges means any day), and
2. every actor of the scene is available on `d` (`Actor::is_available`; empty
   availability means never). A scene without actors passes this.

Ranges reaching past the horizon are clipped.

**A domain is a necessary condition, not a sufficient one.** M1-16 does not
apply the calendar's working days, actor contract days, location availability,
location permits or daylight, nor dependency order. Whatever schedules or
validates must check them itself; being in a domain never excuses another hard
constraint.

## Validation

The first failing step is returned.

| Order | Check | Code | Context names |
|------:|-------|------|---------------|
| 1 | `day_count >= 0` | `InvalidArgument` | the value |
| 2 | `Scene::validate()` (per scene, in order) | `InvalidArgument` | scene and field |
| 2 | location, actor and dependency indices exist | `NotFound` | scene and index |
| 2 | no scene depends on itself | `InvalidArgument` | scene and index |
| 3 | dependencies are acyclic (`Graph::find_cycles`) | `Infeasible` | one cycle, by external id, in shooting order |
| 4 | every domain is non-empty | `Infeasible` | **every** affected scene, in scene order |

Examples:

```
INFEASIBLE: scene dependencies form a cycle (problem instance: cycle S-A -> S-B -> S-C -> S-A)
INFEASIBLE: scene has no feasible day (problem instance: scenes S-2, S-4)
```

## Not checked

- Duplicate external ids. `IdMap` rejects them where ids are mapped to indices;
  `create` does not check again.
- Whether dependency order can be met within the domains.

Cost: `O(days * (actors + scenes))` range lookups plus
`O(scene-actor pairs * days / 64)` bitset words; memory is one bit per scene and
day.

Tests: `tests/engine/problem_instance_test.cpp`; a cycle loaded from JSON is also tested in
`tests/engine/hard_constraint_test.cpp`.
