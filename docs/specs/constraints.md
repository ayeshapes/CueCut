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
| `DailyHourLimit` | on every shooting day the work fits the calendar's regular day plus its allowed overtime (see "Daily hour limit rule") |
| `Turnaround` | between two consecutive working days of an actor, the rest from wrap to call is at least the calendar's `min_turnaround_minutes` (see "Turnaround rule") |
| `DaylightWindow` | a slot starts no earlier than sunrise + `minutes_after_sunrise` and ends no later than sunset - `minutes_before_sunset`, for a scene's own rule and its location's; a day with no sunrise data breaks a scene that has a rule (see "Daylight window rule") |
| `PermitRestrictions` | a slot is on a date its location's permit allows and inside one of its permitted time windows; an empty list restricts nothing on that axis (see "Permit rule") |

Not yet (the registry refuses them): `FixedDateAndLocks`, `EquipmentCapacity`, and `Availability` of kind `Crew` or `Equipment`.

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

### Daily hour limit rule

`DailyHourLimit` (tag chosen by the problem, e.g. `DLIMIT`): on every shooting day (a day with at
least one scene) the day's work fits within the calendar's regular day plus its allowed overtime,
and within `max_daily_working_minutes` when the calendar sets that cap.

**The limit is the one ADR 0015 and `compute_day_overtime` (`overtime.cpp`) use**, so the rule and
the pricing agree about where the limit is. For a day `d` of the calendar:

```
regular(d)  = day_capacity_minutes(d) + meal_minutes_for_day(d)
              (capacity is the working window minus the meals taken, and is already limited to
               max_daily_working_minutes when that cap is set)
allowed(d)  = regular(d) + overtime_limit_minutes
```

**The work of the day** is the exact sum, in minutes, for the scenes in running order
`s_1 .. s_n` (slot order, not start time):

```
load(d) = sum of duration_minutes of s_1 .. s_n                      (scenes)
        + one setup for every location visit                          (setup)
        + transition_minutes x (n - 1)                                (transitions)
        + meal_minutes_for_day(d)                                     (meals)
```

- **Setup.** A visit starts at `s_1` and at every scene whose location differs from the scene before
  it. Its setup is the location's own `setup_minutes` when it states one (a stated 0 is a stated
  0), otherwise the calendar's `buffers().setup_minutes`. Returning to a location pays its setup
  again.
- **Transitions.** The calendar's `buffers().transition_minutes` for each gap between two
  consecutive scenes of the day: `n - 1` of them, none before the first scene.
- **Meals.** The meal minutes the calendar takes that day (0 on a day too short for the lunch to
  fit). They are on both sides of the comparison, so they cancel; they are written in the sum so
  that it reads as the day it describes.
- **Company-move time is not in the sum yet.** See choice 8 below.

**The rule.** A day is legal when `load(d) <= allowed(d)`. Exactly at the limit is legal; one
minute over is a violation. A day with no scene asks nothing.

**A day the calendar does not work** (no hours, a non-working date) has no regular day; a shooting
day there is a violation, as it is for `compute_day_overtime`. The most the day allows is never
read as "just the overtime limit".

A day inside regular hours plus overtime is legal here and its overtime minutes are priced by
`cost()` (ADR 0015); a day past the limit is a violation, never a cost.

| Case (calendar: day 540..1020, one 60 minute meal, overtime limit 60, setup 10, transition 5) | Work | Allowed | Result |
|------|------|---------|--------|
| E1 (L1, setup 20, 200), E2 (L1, 100), E3 (L3, no setup stated, 140) | 440 + (20 + 10) + 2 x 5 + 60 = 540 | 420 + 60 + 60 = 540 | legal, exactly at the limit |
| E1, E2, O3 (L3, 141) | 441 + 30 + 10 + 60 = 541 | 540 | violation, one minute over |
| E1, E3, E2 (back to L1) | 440 + (20 + 10 + 20) + 10 + 60 = 560 | 540 | violation |
| H2 (L2, stated setup 0, 480) | 480 + 0 + 0 + 60 = 540 | 540 | legal |
| H3 (L3, 480) | 480 + 10 + 0 + 60 = 550 | 540 | violation |
| a short day 540..720, no lunch fits: K1 (L2, 240) | 240 + 0 + 0 + 0 = 240 | 180 + 0 + 60 = 240 | legal; K2 (241) is a violation |
| same calendar with `max_daily_working_minutes` 400: J1 (L2, 460) | 460 + 0 + 0 + 60 = 520 | 400 + 60 + 60 = 520 | legal; J2 (461) is a violation |

`explain` names the day by day index and the scenes by external id, and gives every part of the sum:
`day 0 (scenes E1, E2, O3): needs 541 minutes (scenes 441, setup 30, transitions 10, meals 60) but
at most 540 are allowed (regular day 480 plus 60 overtime)`. A day the calendar does not work reads
`day 4 (scenes K1): the calendar does not work this day`.

The validator checks the same rule with its own code (`validator.md`): one violation per breaching
day, on the scene at which the running total first passes the limit.

Tests: `tests/engine/hard_constraint_test.cpp` (`HardConstraintDailyHourLimit`; every value above is
worked out in the comments there, and a seeded random test checks `can_place` against
`is_satisfied`).

### Turnaround rule

`Turnaround` (tag chosen by the problem, e.g. `REST`): the rest between an actor's wrap on one
working day and their next call is at least the calendar's `min_turnaround_minutes`. A minimum of 0
means no rule.

For an actor and a day, over the actor's scenes (those that list the actor) on that day:

```
wrap(d) = the latest end_minute        (the end of the actor's last scene that day)
call(d) = the earliest start_minute    (the start of the actor's first scene that day)
```

The actor's **working days** are the days on which they have at least one scene. For two
**consecutive** working days `e < d` of the same actor (no working day of theirs between):

```
rest(e, d) = (d - e) x 1440 + call(d) - wrap(e)        minutes
```

The rule holds when `rest(e, d) >= min_turnaround_minutes` for every such pair of every actor. **A
gap exactly equal to the minimum is legal; one minute under is a violation.** Days with no work of
the actor between `e` and `d` only add 1440 minutes each. Different actors are never compared, and a
scene with several actors is checked for each of them. Only consecutive working days are compared:
a pair with a working day between is not (the pairs through that day are).

`can_place(S, p)` looks at both neighbours of the inserted slot, for each actor of its scene: the
actor's previous working day against the placed day, and the placed day against their next working
day. The placed day counts the new slot, so an actor who already works that day gets a new wrap
and call (a slot that ends later moves the wrap; one that starts earlier moves the call). No other
pair changes, so no other pair is looked at.

| Case (minimum 660) | Gap | Result |
|--------------------|-----|--------|
| A1 wraps day 0 at 1320; calls day 1 at 540 | 1440 + 540 - 1320 = 660 | legal, exactly at the minimum |
| the same, calling at 539 | 1440 + 539 - 1320 = 659 | violation, one minute under |
| wraps day 0 at 1380; next call day 2 at 0 | 2880 + 0 - 1380 = 1500 | legal |
| day 0: scenes 540-600 and 1260-1320; day 1: scenes 600-660 and 539-599 | wrap 1320, call 539: 659 | violation (latest end, earliest start) |
| A1 wraps day 0 at 1320; A2 calls day 1 at 0 | not compared | legal |
| minimum 0, wrap 1439 on day 0, call 0 on day 1 | 1 | legal: no rule |

`explain` names the actor, the two days by day index and the two scenes by external id:
`actor A1: wraps on day 0 at minute 1320 (scene X) and is next called on day 1 at minute 539 (scene
Y): 659 minutes of rest, at least 660 are required`. The validator checks the same rule with its own
code (`validator.md`): one violation for each pair that is too short, on the scene that holds the
later call.

Tests: `tests/engine/hard_constraint_test.cpp` (`HardConstraintTurnaround`; the values above are
worked out in the comments there, and a seeded random test checks `can_place` against
`is_satisfied`).

### Daylight window rule

`DaylightWindow` (tag chosen by the problem, e.g. `DAYLIGHT`, no parameters): a scene that has a
daylight rule is shot inside the daylight of its day. Sunrise and sunset are the production
calendar's (`daylight_for_day`, ADR 0019, minutes of the day, `[sunrise, sunset)`); the offsets come
from the rule. A scene is under the rule of its own `daylight` and, separately, under the `daylight`
of its location; with both, both must hold. A scene with no rule anywhere is never judged.

For a slot `[start, end)` on a day with sunrise `R` and sunset `S`, under a rule `{after, before}`:

```
from = R + minutes_after_sunrise        to = S - minutes_before_sunset
legal  when  start >= from  and  end <= to           (both ends inclusive)
```

**End exactly at the limit is legal; one minute past it is a violation**, and so is a start one
minute early. When `from >= to` the rule leaves no time and no slot satisfies it.

**A day with no sunrise and sunset data cannot satisfy a rule.** A scene with a rule on such a day
is a violation with its own explanation ("has a daylight rule, but the calendar has no sunrise and
sunset for that day"), reported once however many rules the scene has. It is never read as "all
day". A scene with no rule is fine on any day, with data or without.

| Case (day 0: sunrise 360, sunset 1200; rule {30, 60}) | Window | Result |
|-------------------------------------------------------|--------|--------|
| slot 390..450 | from 390 to 1140 | legal, starts exactly at the limit |
| slot 389..449 | | violation, one minute early |
| slot 1080..1140 | | legal, ends exactly at the limit |
| slot 1081..1141 | | violation, one minute late |
| same rule, day with no data | none | violation, "no sunrise and sunset" |
| location rule {15, 15}, no scene rule, slot 374..434 | from 375 to 1185 | violation of the location's rule |
| rule {600, 600} | from 960 to 600 | always a violation: "leaves no time" |

`explain` names the scene by external id, the day by index, the slot and the window, and which
rule is broken (the scene's own, or the location's by id). The validator checks the same rule with
its own code (`validator.md`), one violation for each broken rule, the scene's own first.

Tests: `tests/engine/hard_constraint_test.cpp` (`HardConstraintDaylightWindow`, with a seeded random
test of `can_place` against `is_satisfied`), `tests/validator/` and the case
`daylight_window.json`.

### Permit rule

`PermitRestrictions` (tag chosen by the problem, e.g. `PERMIT`, no parameters): a scene is shot at a
location only on a date, and at an hour, that the location's `PermitRules` allow. It is its own
constraint, separate from `DaylightWindow` and from location availability.

**A permit restricts, so an empty list means no restriction on that axis** (the reverse of
availability, domain model):

| `permitted_dates` | `time_windows` | Meaning |
|-------------------|----------------|---------|
| empty | empty | unrestricted: any day, any time |
| set | empty | only those days, any time of day |
| empty | set | any day, only inside the windows |
| set | set | only those days, and inside the windows on each of them |

A slot `[start, end)` on day `d` is legal when `d` is in a permitted date range (or there are none)
**and** the slot lies entirely inside **one** permitted window (or there are none). **Windows that
touch or overlap are one window** (08:00-12:00 and 12:00-17:00 allow 11:00..13:00). **A slot ending
exactly at a window's end, or starting exactly at its start, is legal**; a slot one minute outside is
a violation. Availability is not looked at here (`Availability`, kind `Location`, is its own rule).
The evaluator asks the location (`Location::is_permitted`), so the domain logic is unchanged.

| Case (windows 480..720 and 720..1020, 1080..1200; dates 0 and 2) | Result |
|-------------------------------------------------------------------|--------|
| day 0, 480..540 | legal, starts exactly at the first window |
| day 0, 1140..1200 | legal, ends exactly at the last window |
| day 0, 479..539 / 1140..1201 | violation, one minute outside |
| day 0, 700..760 | legal, crosses the join at 720 |
| day 0, 1000..1100 | violation, spans the gap 1020..1080 |
| day 1, 480..540 | violation, the day is not permitted |
| day 1, 400..460 | violation, the day only (the hours are not judged on top of it) |

`explain` names the scene, the day by index and the location by external id, and says either that
the location's permit does not allow shooting on that day or the slot and the permitted windows.
The validator checks the same rule with its own code (`validator.md`): one violation per slot, on the
scene, naming the day when the day is not permitted and the hours otherwise.

Tests: `tests/engine/hard_constraint_test.cpp` (`HardConstraintPermitRestrictions`, with a seeded
random test of `can_place` against `is_satisfied`), `tests/validator/` and the case
`permit_restrictions.json`.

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
6. **The soft `OVERTIME` constraint must not score priced minutes.** Overtime minutes are money
   (`overtime.hpp`, [cost-model.md](cost-model.md#overtime-overtimehpp), ADR 0015): an actor's
   minutes beyond the regular day are an `OVERTIME` cost line, and a penalty on the same minutes
   would count them twice. Its penalty function, when it exists, may score only overtime that is
   not priced as money. The hard day limit is separate: a day beyond the calendar's overtime
   limit is a violation of the calendar, never a cost. The cost evaluator (M4-10, ADR 0016) leaves
   every soft constraint unscored, so nothing is counted twice today; the rule binds the penalty
   function when it exists (`TODO(M4-NEW)`: the objective, v0.5).
7. **`DailyHourLimitParams` are validated and carried, not read.** `max_minutes` and
   `allowed_overtime_minutes` must still be valid (1..1440, sum at most 1440), but the limit the
   evaluator and the validator apply is the calendar's (`day_capacity_minutes`, the overtime limit,
   `max_daily_working_minutes`), so that it is the limit the pricing uses. A tighter figure in the
   spec does not tighten the rule. `cuecut validate` gives the widest valid figures
   (`{1440, 0}`). Open: whether the spec's figures should be able to tighten the calendar's.
8. **Company-move time is not counted yet.** The sum above has no term for travel between
   locations. `ProblemInstance` holds no travel matrix (it lives in `CostProfile`), the hard
   constraint evaluators and the validator are given only the problem and the schedule, and the
   validator may not include the travel headers. Until the matrix is available to them (an
   instance field, or a closure passed to the evaluator), a day with company moves can be legal here
   and still longer than the calendar allows. The term is `+ duration of the travel closure's leg`
   between consecutive scenes at different locations, on the same side as the transitions.
9. **The work is a sum, `compute_day_overtime` measures a span.** The limit is the same; the
   quantity compared with it is not. `compute_day_overtime` measures from the first slot's start to
   the last slot's end, this rule adds up scene time, setup, transitions and meals. A day with
   gaps between its slots can pass this rule and still be refused by `cost()`, and a day whose slots
   are shorter than its scenes can pass `cost()` and fail here. Open: whether the rule should also
   require the span to fit.
10. **`TurnaroundParams` are validated and carried, not read.** Like choice 7: `min_rest_minutes`
    must still be 1..1440, but the minimum applied is the calendar's `min_turnaround_minutes`, and
    0 there means no rule. `cuecut validate` gives the least valid figure (`{1}`). Open: whether the
    spec's figure should be able to raise the calendar's minimum.
11. **Wrap and call are by time, not by running order.** The wrap is the latest `end_minute` and
    the call the earliest `start_minute` among an actor's slots of a day, so a day whose slots are
    not in time order is judged by its times. The rule does not check that the slots are in time
    order or that they do not overlap (`Schedule` stores them unchecked).
12. **A day is 1440 minutes.** Times are minutes within a day (`0..1440`), so a scene cannot wrap
    after midnight, and the gap formula counts every day as 1440 minutes (the engine knows no dates,
    ADR 0002).
