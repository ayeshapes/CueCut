# Constraints and locks (`constraint.hpp`, `lock.hpp`, `hard_constraint.hpp`)

`constraint.hpp` and `lock.hpp` are types only: they describe a constraint or lock and
validate it. Hard constraints are evaluated through `hard_constraint.hpp` (below, ADR 0007).
Soft-constraint penalties and the evaluation of locks belong to later tickets.

## Constraint types (Technical Proposal 5.1 and 5.2)

| Type | Name | Section | Strength | Parameters |
|------|------|---------|----------|------------|
| `Availability` | `AVAILABILITY` | 5.1 actor/location/resource availability | hard only | `AvailabilityParams{kind}` (Actor, Location, Crew, Equipment) |
| `ContractWindow` | `CONTRACT_WINDOW` | 5.1 contract start and stop | hard only | none |
| `FixedDateAndLocks` | `FIXED_DATE_AND_LOCKS` | 5.1 fixed scene date, locked day, time lock | hard only | none (the locks carry the data) |
| `DailyHourLimit` | `DAILY_HOUR_LIMIT` | 5.1 | hard only | `max_minutes` 1..1440, `allowed_overtime_minutes` >= 0, sum <= 1440 |
| `Turnaround` | `TURNAROUND` | 5.1 | hard only | `min_rest_minutes` 1..1440 |
| `Dependencies` | `DEPENDENCIES` | 5.1 | hard only | none |
| `DaylightWindow` | `DAYLIGHT_WINDOW` | 5.1 | hard only | none |
| `PermitRestrictions` | `PERMIT_RESTRICTIONS` | 5.1 | hard only | none |
| `EquipmentCapacity` | `EQUIPMENT_CAPACITY` | 5.1 | hard only | none |
| `ActorIdleTime` | `ACTOR_IDLE_TIME` | 5.2 hold days and idle hours | soft only | `count_hold_days`, `count_idle_hours` (at least one) |
| `CompanyMoves` | `COMPANY_MOVES` | 5.2 | soft only | none |
| `Overtime` | `OVERTIME` | 5.2 | soft only | none |
| `PreferredDates` | `PREFERRED_DATES` | 5.2 | soft only | none |
| `LocationGrouping` | `LOCATION_GROUPING` | 5.2 location grouping and splits | soft only | none |
| `ScheduleDisruption` | `SCHEDULE_DISRUPTION` | 5.2 disruption vs a baseline | soft only | none |

Data a constraint checks (availability bitsets, contract intervals, preferred
dates per scene, the baseline schedule) lives on the model types or is a solver
input, not in the parameter bag.

## ConstraintSpec

`ConstraintSpec::create(Spec)` returns `InvalidArgument` (message names the field, context
names the tag) when:

- the tag is malformed (see Tags) or the type or strength is not a defined value,
- the type does not allow the strength (`strength_policy`, `allows_strength`),
- the parameters are the wrong kind for the type, or a value is out of range (table above),
- **hard**: `weight != 0` or a rank is present (neither has meaning for a hard constraint),
- **soft**: `weight` outside `1..kMaxWeight` (1,000,000), or a negative rank. A lower rank
  means more important; how rank and weight combine is the objective's job (later ticket).

`ConstraintSet::add` keeps insertion order and returns `AlreadyExists` for a repeated
tag (case-sensitive, regardless of type), leaving the set unchanged.

### Tags

1 to 64 characters from `A-Za-z0-9_.:-`, starting with a letter or digit. No spaces,
slashes or quotes, so a tag is safe in logs, JSON and URLs. Locks use the same rule.

## LockSpec

| Kind | Target | Value | Meaning |
|------|--------|-------|---------|
| `Scene` | `SceneIdx` | `DayIdx` | the scene is shot that day |
| `Day` | `DayIdx` | `vector<SceneIdx>` | the day holds exactly these scenes, any order; empty = no shooting |
| `Location` | `DayIdx` | `LocationIdx` | the unit is at that location that day |
| `Actor` | `ActorIdx` | `DayIdx` | the actor works that day |
| `Time` | `SceneIdx` | `Interval` | the scene's slot lies inside the window (non-empty, one day) |
| `Sequence` | `SceneIdx` | `int32` | the scene is at that 0-based position within its day |
| `Schedule` | `string` (baseline ref) | `DayIdx` | days `[0, value)` stay as in the baseline; `value >= 1` |

`LockSpec::create` rejects a target or value of the wrong type for the kind, invalid
(negative) indices, a day lock that lists a scene twice, a bad time window, a negative
position, an empty baseline ref, and a malformed tag. Indices are checked for being
valid, not for existing: that needs the problem, so the problem validator does it.

## Hard constraint evaluators (`hard_constraint.hpp`)

A `HardConstraint` is the evaluator of one hard `ConstraintSpec`; it carries the spec's tag.
`HardConstraintRegistry` holds them in registration order with unique tags.

| Call | Meaning |
|------|---------|
| `is_satisfied(problem, schedule)` | the whole schedule respects the rule |
| `can_place(problem, schedule, placement)` | adding `placement` keeps the rule; a `Placement` is the day, the position among that day's slots and the `Slot` |
| `explain(problem, schedule)` | never empty: `<tag> [TYPE]: <rule>` then `Satisfied.` or `Violated: ...`, naming scenes by external id and days by day index |
| `make_hard_constraint(spec)` | the evaluator for a hard spec |
| `HardConstraintRegistry::from_constraints(set)` | one evaluator per hard spec, in set order; soft specs are skipped |
| `registry.add`, `find`, `is_satisfied`, `can_place` | register (unique tag), look up, and check all constraints |

Rules:

1. **`can_place` agrees with `is_satisfied`.** When `is_satisfied(S)` holds,
   `can_place(S, p) == is_satisfied(S + p)`. If `S` already breaks the rule, `can_place` says
   nothing useful.
2. **A schedule is judged by what it contains.** An unplaced scene breaks no rule, so a placed
   scene whose dependency is not placed yet is not a `Dependencies` breach. That every scene is
   placed is for the validator.
3. **Strict.** A schedule with another day or scene count than the problem is never
   satisfied. A placement `Schedule::add_scene` would refuse (scene already placed, day or
   position out of range, bad times) can never be placed. The registry does the same checks.
4. **A hard constraint without an evaluator is an error**, not a constraint quietly left out:
   `make_hard_constraint` and `from_constraints` return `InvalidArgument` with the tag as context.

Evaluators exist for:

| Type | Rule |
|------|------|
| `Availability`, kind `Actor` | every actor of a scene `is_available` on its day |
| `Availability`, kind `Location` | the location of a scene `is_available` on its day |
| `ContractWindow` | every actor of a scene `is_within_contract` on its day (start and stop day both inclusive) |
| `Dependencies` | each placed dependency is on an earlier day, or the same day at an earlier slot position |

Not yet (the registry refuses them): `FixedDateAndLocks`, `DailyHourLimit`, `Turnaround`,
`DaylightWindow`, `PermitRestrictions`, `EquipmentCapacity`, and `Availability` of kind `Crew` or
`Equipment`.

### Availability and contract rules (M4-15)

Each of the three rules is its own constraint with its own tag and its own explanation, so a
schedule that breaks one reports that tag and no other:

| Tag (chosen by the problem) | Type | Breached when | `explain` names |
|-----------------------------|------|---------------|-----------------|
| e.g. `AV-ACTOR` | `Availability`, kind `Actor` | an actor of the scene is not available on its day | scene, day, each unavailable actor |
| e.g. `AV-LOC` | `Availability`, kind `Location` | the scene's location is not available on its day | scene, day, location |
| e.g. `CONTRACT` | `ContractWindow` | an actor is before the contract start or after the contract stop | scene, day, each actor outside the contract |

- **Contract days are inclusive at both ends.** With a contract of days 2..4, days 2, 3 and 4 are
  allowed and days 1 and 5 are not. A missing start or stop leaves that side open.
- **Availability and contract are separate rules.** An actor who is available but outside the
  contract breaks only the contract tag, and the other way round.
- **Empty actor availability means never available** (domain model). A scene whose actor is
  never available has no feasible day, so `ProblemInstance::create` refuses it (`Infeasible`,
  naming the scene) and no schedule can be built for `AV-ACTOR` to judge. The rule is observable
  at problem build time, not as a breach.
- **Resource (crew and equipment) availability is not evaluable yet.** `ProblemInstance` holds
  no crew or equipment and a `Scene` states no demand for them, and what empty crew or equipment
  availability means is a Release 2 decision (see the domain model). The registry therefore
  refuses `Availability` of kind `Crew` and `Equipment` with `InvalidArgument` naming the tag,
  as it does for every hard type without an evaluator. Nothing is skipped silently.

Tests: `tests/engine/hard_constraint_test.cpp`. The M4-15 tests use one fixture of six days in
which each scene can break exactly one rule, and each expected value is calculated in a comment.

### Dependency rule (M4-19)

`Dependencies` (tag chosen by the problem, e.g. `DEPS`): a scene is shot after every scene it
depends on. Equivalently, a scene is shot before every scene that depends on it.

| Placement of the predecessor `P` and the dependent `Q` | Result |
|--------------------------------------------------------|--------|
| `P` on an earlier day than `Q` | allowed |
| same day, `P` at a lower slot than `Q` (other scenes may sit between) | allowed |
| same day, `P` at a higher slot than `Q` | breach |
| `P` on a later day than `Q` | breach |
| `P` not placed | **not** a breach (rule 2 above): only placed scenes are judged |

- A scene with several dependencies is checked against each; `explain` names only the broken
  ones, as `scene Q (day d, slot s) is not after its dependency P (day d, slot s)`.
- An unplaced predecessor does not free it to go anywhere: once the dependent is placed,
  `can_place` still refuses any slot for the predecessor that would come after the dependent.
  That every scene is placed is the validator's check.
- **Cyclic input never reaches the evaluator.** `ProblemInstance::create` rejects it with
  `Infeasible` ("scene dependencies form a cycle", context: one cycle by external id), so an
  instance loaded from JSON is rejected the same way. A cycle is reported before an empty-domain
  error. See [problem-instance.md](problem-instance.md).

Tests: `tests/engine/hard_constraint_test.cpp` (the M4-19 fixture has scenes P, Q, R, X over
three days; hand calculations are in the comments).

## Choices to know about

1. **Hard-only and soft-only.** The proposal gives hard constraints (5.1) and soft
   constraints (5.2) as separate lists, so every 5.1 type is hard only and every 5.2 type is
   soft only. Allowing both for a type is a one-line change in `strength_policy`; the
   weight/rank rules already follow the strength, not the type.
2. **The proposal rows are not one-to-one with enum values** where a row names several
   things: "actor, location, resource availability" is one type with a `kind` parameter;
   "fixed scene date, locked day, time lock" is one type whose data is the locks.
3. **Penalty functions are not stored.** The proposal says each soft constraint has a
   penalty function; it is fixed per type and implemented with the objective, so the spec
   carries only the weight and rank.
4. **Weights are integers**, no floating point (project rule), capped so that weight times
   a penalty cannot overflow `int64`.
5. **Hard constraints cannot be given a weight or rank**, so nothing can quietly make one
   look soft.
