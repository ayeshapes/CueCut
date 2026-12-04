# Independent validator (`engine/validator/`, ticket M4-22)

`cuecut::validator::validate(problem, constraints, schedule)` returns every hard-constraint
violation of a finished schedule. It is the check behind the rule "every returned schedule passes
the independent validator" (README). Its answer is only worth something if it does not come from the
same code as the search, so the boundary below is enforced, not just intended (ADR 0008).

## Interface (`cuecut/validator/validator.hpp`)

```cpp
struct Violation { std::string tag; std::string scene_id; std::string explain; };
Result<std::vector<Violation>> validate(const ProblemInstance&, const ConstraintSet&, const Schedule&);
```

- `tag`: the constraint's tag, or `cuecut:unplaced` for the built-in completeness check.
- `scene_id`: the scene's external id. `explain`: plain language naming scene, day and the actor,
  location or dependency at fault; the templates are in "Explanation text" below. The API's
  `Violation.day` is not carried yet; the day is in the text.
- Empty list = valid. Soft constraints are not checked.
- One violation per cause: each unavailable actor, each actor outside the contract, each dependency
  that is not before the scene.
- **Order is fixed:** unplaced scenes (scene order), then each hard constraint in the set's order;
  within one constraint day by day and slot by slot (availability, contract) or scene by scene
  (dependencies), day by day (daily hour limit), actor by actor and then day by day (turnaround), or
  day by day and slot by slot (daylight, permit).
  Same input, same output.

## What it checks

| Tag | Source | Breached when |
|-----|--------|---------------|
| set's tag, `Availability` / Actor | M4-15 | an actor of the scene is not available on its day |
| set's tag, `Availability` / Location | M4-15 | the scene's location is not available on its day |
| set's tag, `ContractWindow` | M4-15 | an actor is before the contract start or after the stop (both inclusive) |
| set's tag, `Dependencies` | M4-19 | a placed dependency is on a later day, or the same day at an equal or later slot |
| set's tag, `DailyHourLimit` | this spec, constraints.md | a shooting day's work (scene durations, setup per location visit, transitions, meals) is more than the calendar's regular day plus overtime allow; or a shooting day on a day the calendar does not work |
| set's tag, `Turnaround` | this spec, constraints.md | an actor's rest between their wrap on one working day and their call on their next working day is shorter than the calendar's minimum turnaround (0: no rule) |
| set's tag, `DaylightWindow` | this spec, constraints.md | a slot starts before sunrise + the rule's first offset or ends after sunset - its second offset, for the scene's own rule or its location's; or a scene with a rule is on a day the calendar has no sunrise and sunset for |
| set's tag, `PermitRestrictions` | this spec, constraints.md | a slot is on a day its location's permit does not allow, or not inside one permitted time window (an empty list restricts nothing) |
| `cuecut:unplaced` | M4-14 rule 2 | a scene of the instance is not in the schedule |

An unplaced predecessor is reported as unplaced and not also as a dependency breach.

The daily hour limit is a rule about a day, not a scene: one violation for each day over the limit,
carried by the scene at which the running total, counted in running order, first passes what the day
allows (or by the day's first scene when the calendar does not work that day). The sum and the limit
are defined in [constraints.md](constraints.md#daily-hour-limit-rule); the check is written again in
`validator.cpp` from that definition and does not call the evaluator. Company-move time is not in the
sum yet (constraints.md, choice 8).

Turnaround is a rule about an actor's consecutive working days: one violation for each pair that is
too short, on the scene that holds the later call (the actor's earliest start that day). The wrap is
the latest end and the call the earliest start of the actor's scenes of a day; the rest is
`(later day - earlier day) x 1440 + call - wrap`. A scene with several short actors gives one
violation for each, actor by actor. The definition is in
[constraints.md](constraints.md#turnaround-rule); the check is written again in `validator.cpp` and
does not call the evaluator.

Daylight is a rule about a slot: for each slot, the scene's own rule first and then its location's,
one violation for each rule that is broken, or one violation when the day has no sunrise and sunset
and the scene has a rule. Permit is a rule about a slot too: one violation, naming the day when the
day is not permitted and the hours (with touching windows joined) when it is. Both are defined in
[constraints.md](constraints.md#daylight-window-rule) and
[constraints.md](constraints.md#permit-rule); each check is written again in `validator.cpp` from
that definition and does not call the evaluator. The validator reads only the calendar's
`daylight_for_day`, the scene's and location's `daylight`, and the location's `permit()` lists, not
`Location::is_permitted`.

## Explanation text (ticket M4-29)

`explain` is what a user reads, so it must not need a developer to interpret it. The templates are
pure string functions in `cuecut/validator/explain.hpp` (`engine/validator/src/explain.cpp`); the
validator passes them the scene, the day and the thing in conflict, nothing else.

Rules for every message:

- It names the scene, the day and the thing in conflict, by external id or, when there is one, name.
- **Days are numbered from 1.** The schedule's `DayIdx` 0 is "day 1" (a person counts shoot days
  from 1). The conversion is in `explain::day_text`, in one place.
- No tag, index, slot number or code; no developer vocabulary. `Explain.NoMessageUsesDeveloperVocabulary`
  scans the output of every template, named and unnamed, for `tag`, `index`, `slot`, `null`, `id=`,
  `idx`, `constraint`, `cuecut:` and `day 0`.
- One sentence, ending in a full stop (`Explain.EveryMessageIsOneSentenceEndingInAFullStop`).
- Each template has a golden test with the exact sentence (`explain_test.cpp`).

| Violation | Text (SD on day index 1, A1 an actor with no display name) |
|-----------|-----------------------------------------------------------|
| actor not available | Scene SD is on day 2, but actor A1 is not available that day. |
| location not available | Scene SE is on day 2, but location L2 is not available that day. |
| actor outside the contract | Scene SC is on day 3, but actor A2 is not under contract that day. |
| dependency, same day, wrong order | Scene SB is shot before scene SA on day 1, but SB needs SA to be shot first. |
| dependency on a later day | Scene SB is on day 1, but it needs scene SA to be shot first, and SA is not shot until day 3. |
| day over the limit | Scene SE is on day 1, and with it the day's work takes 360 minutes, but at most 330 minutes are allowed. |
| day the calendar does not work | Scene SE is on day 5, but the company does not work that day. |
| turnaround too short | Scene SD is on day 2, but actor A1 wraps on day 1 and has only 600 minutes of rest before this call, and at least 660 minutes are required. |
| outside the daylight rule | Scene SD is on day 1 from 06:10 to 07:10, but its daylight rule allows it only from 06:30 to 19:00. (a location's rule: "the daylight rule of location L2"; no time left: "leaves no time that day") |
| no sunrise data | Scene SD is on day 3 and has a daylight rule, but the calendar has no sunrise and sunset for that day. |
| day not permitted | Scene SD is on day 3, but the permit for location L2 does not allow shooting that day. |
| hours not permitted | Scene SD is on day 1 from 06:10 to 07:10, but the permit for location L2 allows shooting only from 08:00 to 12:00 and from 13:00 to 17:00. |
| scene not placed | Scene SC is not scheduled on any day. |

With a display name the actor or location is named by it, in place of "actor A1" or "location L2":
"Scene S-104 is on day 3, but Maya Khan is not available that day."

**Names are not wired yet.** The validator reads only external ids from actors and locations, so
today's text says "actor A1". `explain::Named` already carries a display name and the templates
use it (golden tests for both forms); the one call site that fills it is marked
`TODO(M4-29)` in `validator.cpp`.

**A new hard constraint gets its template in the same ticket as its check.** Types without a check
(`FixedDateAndLocks`, `EquipmentCapacity`) are refused by
`validate`, so no violation can exist without a template. No
template is written for them today; each has its own `TODO(M4-29)` at the end of `explain.cpp`. Add
the function and its golden test in `explain_test.cpp`, then read the sentence aloud: if it needs a
developer to interpret it, rewrite it.

Contract breaches have one text for "before the start" and "after the stop": the actor's contract
dates are not read through the validator's model access, and "not under contract that day" is true
and clear for both.

## The validate command (ticket M5-12)

```
cuecut validate <instance.json> <schedule.json> [--format text|json]
```

`cli/validate/` (library `cuecut_cli_validate`, entry point `cuecut::cli::run_validate`). It reads the
two files, loads the instance with the engine's loader, places the schedule file's scenes, and prints
what `validate` returns. It contains no scheduling logic and no rule of its own: the judging is the
validator's, the wording is `explain`'s. It judges by the standard hard-constraint set
(`standard_constraints()`: actor availability, location availability, contract window, dependencies,
daily hour limit, turnaround, daylight window, permit restrictions; tags `actor-availability`,
`location-availability`, `contract-window`, `dependencies`, `daily-hour-limit`, `turnaround`,
`daylight-window`, `permit-restrictions`).

| Exit code | Meaning |
|-----------|---------|
| 0 | valid: no violation |
| 1 | bad input: wrong arguments, a file that cannot be read, JSON that does not parse, an instance the loader refuses as malformed, a schedule file that is not this instance's (other number of days, unknown scene, a scene placed twice, minutes that are not whole numbers) |
| 2 | violating: one or more hard constraints are broken; or the instance is well formed but infeasible (the loader's `Infeasible`: a scene with no feasible day, a dependency cycle) |
| 3 | internal error: a bug in CueCut, including the validator refusing input the command already checked, or an exception escaping the command |
| 4 | reserved for cancellation; never returned |

The code follows the failure's `StatusCode` (`cli/README.md`, "Exit codes"), never its message text.

On exit 1, stdout is empty and stderr holds `cuecut validate: <what is wrong>`; a usage error adds
the usage line. On 0 and 2 stderr is empty.

**Text** (default): `The schedule is valid.`, or `The schedule has N violation(s):` and one
`  - <explanation>` line per violation, in the validator's order. No tags or indices.
**JSON**: `{"valid", "violation_count", "violations": [{"message", "scene", "tag"}]}`, keys in
alphabetical order, two-space indent, trailing newline.

**Deterministic:** the output is a function of the two files' contents and the format. No time, no
random, no environment, no unordered container; the validator's order is fixed. The test runs each
case three times and compares bytes.

**Schedule file:** `{ "days": [ [ { "scene": "S1", "start": 540, "end": 600 }, ... ], [], ... ] }`:
one array per day of the instance (position is the day), slots in running order, scenes by external
id, times in whole minutes. Other keys are ignored, so the violation-injection case files
(`tests/fixtures/violations/cases/`) are valid schedule files.

## Errors (`InvalidArgument`, never a constraint left out)

- the schedule has other day or scene counts than the instance;
- a **hard** constraint has no check here: every type not in the table, and `Availability` of kind
  Crew or Equipment (no data in the instance). The context names the tag. This is the same
  rule as ADR 0007; a validator that skipped it would report a clean schedule it never checked;
- any constraint tag (hard or soft) starts with `cuecut:`, which is reserved for built-in checks.

## Not covered yet

Slot order by time and overlapping slots (`Schedule` stores them unchecked); `FixedDateAndLocks`,
`EquipmentCapacity`; company-move time in
the daily hour limit. Each
arrives with its own ticket and its own check here, written from the rule and not from the search's.

## The boundary

The validator may use the engine's **data model** and nothing else of the engine.

1. **Link list.** `cuecut_validator` links `cuecut_engine` and `cuecut_warnings` only. The top-level
   `CMakeLists.txt` fails the configure step otherwise, as it does for the engine itself.
2. **Include allow list and deny-list.** `tools/check_validator_boundary.sh` scans every file under
   `engine/validator/` and fails when an include is not one of: a standard library header, a
   `cuecut/validator/` header, a private header inside the directory, or an engine model header from
   `ALLOWED_ENGINE_HEADERS` (`actor constraint ids location problem_instance
   production_calendar result scene schedule status`). On top of that, **the deny-list**,
   `tools/validator_deny_list.txt`, is the one file to edit: an include path, a namespace or a CMake
   line that contains an entry fails with a message naming the entry. It lists the future search
   directories (`engine/search/`, `engine/optimizer/`, `engine/generator/`) and the words search,
   optimiz, solver, generator, neighbourhood, objective, tabu, anneal and hard_constraint. Any other
   header fails as "not on the allow list", so a search header with an innocent name cannot slip in.
   Also failing: a CMake file that compiles a file from outside the directory. A missing or empty
   deny-list is an error (exit 2), never a pass.

   **When the search gets a new directory or target:** add one line to `tools/validator_deny_list.txt`
   (a path with slashes for a directory, a single word for a name denied everywhere). Nothing else
   changes; `test_a_new_deny_list_entry_blocks_an_otherwise_allowed_header` shows that one line is
   enough. Its header comment repeats these rules.
3. **Where it runs.** ctest (`ValidatorBoundary.NoSearchHeaderIsIncluded`, and
   `ValidatorBoundary.CheckerFailsWhenASearchHeaderIsAdded`, which adds a search include to a copy
   and expects failure) and the `validator boundary` CI job, which needs no build.

`hard_constraint.hpp` (ADR 0007) is on the forbidden side on purpose: it is the interface the search
uses (`can_place`). The validator re-implements the six rules instead of calling it. Only a test
(`ValidatorAgreement`) includes it, as an oracle: on all 2,520 complete schedules of the test problem
both must name the same violated tags.

To let the validator use another model header, add it to `ALLOWED_ENGINE_HEADERS` in the same pull
request and justify it in review: that list is the boundary.

**Known gap.** The link list cannot stop the validator reaching the search headers while the model
and the search share `cuecut_engine`'s include directory; the allow list is what does. When the search
lands, split the data model into its own target (for example `cuecut_model`) and let the validator link
only that. The search must not link `cuecut_validator`.

## Violation injection suite (ticket M4-23)

For every constraint the validator checks, there is a hand-written schedule broken in exactly that
way, and a known good one. `tests/validator/violation_injection_test.cpp` runs them; the data is in
`tests/fixtures/violations/`:

- `instance.json`: the problem all cases share (3 days, 2 locations, 4 actors, 6 scenes S1 to S6;
  sunrise 360 and sunset 1200 every day, S4 with a daylight rule {180, 0} (window 540..1200), and
  LOC2 with a permit of one window 540..1380, both added for `DAYLIGHT` and `PERMIT` without
  moving any other case: every slot the older cases give S4 and S2 is inside them;
  a calendar that works Monday to Wednesday 540..840 with overtime limit 30 and transition 15, so a
  day allows 330 minutes; minimum turnaround 660).
  It is separate from the instance in `validator_fixture.cpp` because that one cannot isolate each
  constraint (an actor-availability breach there always also breaks a dependency or a contract).
  Scene indices follow the order of `"scenes"`. Constraint set: `make_constraints()`.
- `cases/*.json`: one file per case.

| Case file | Constraint | Expected |
|-----------|------------|----------|
| `known_good.json` | none | no violations |
| `availability_actor.json` | `AV-ACTOR` | `AV-ACTOR/S1` |
| `availability_location.json` | `AV-LOC` | `AV-LOC/S2` |
| `contract_window_after_stop.json` | `CONTRACT` | `CONTRACT/S3` |
| `contract_window_before_start.json` | `CONTRACT` | `CONTRACT/S4` |
| `contract_window_both_sides.json` | `CONTRACT` | `CONTRACT/S4`, `CONTRACT/S3` (day order, not scene order) |
| `dependencies_same_day.json` | `DEPS` | `DEPS/S6` |
| `dependencies_later_day.json` | `DEPS` | `DEPS/S6` |
| `daily_hour_limit.json` | `DLIMIT` | `DLIMIT/S2` (360 minutes of work against 330 allowed) |
| `turnaround.json` | `TURN` | `TURN/S5` (600 minutes of rest against 660 required) |
| `daylight_window.json` | `DAYLIGHT` | `DAYLIGHT/S4` (starts at 480, the rule opens at 540) |
| `permit_restrictions.json` | `PERMIT` | `PERMIT/S2` (ends at 1440, the permit closes at 1380) |
| `unplaced_scene.json` | `cuecut:unplaced` | `cuecut:unplaced/S2` |

### Case file format

```json
{
  "description": "one line: what is broken",
  "constraint": "DEPS",
  "calculation": ["hand calculation, one line per step"],
  "days": [ [ { "scene": "S1", "start": 540, "end": 600 } ], [], [] ],
  "expected": [ { "tag": "DEPS", "scene": "S6" } ]
}
```

- `constraint`: the one tag the case breaks, or `null` for a schedule that breaks nothing.
- `calculation` is required and not empty: the expected answer is worked out by hand, in the file.
- `days`: one array per day of the instance, slots in order; times are whole minutes (integers).
- `expected`: the violations in the validator's fixed order, one per cause. Every entry carries the
  case's `constraint`; `null` means the list is empty and a tag means it is not.

The test checks that the validator returns exactly the `expected` list, and that the set of tags it
returns is exactly `{constraint}`: no unrelated tag. A malformed case file fails with its name.

### Adding a case for a new constraint

1. Add the constraint to `make_constraints()` (the constraint's own ticket does this anyway).
2. Add **one file** under `tests/fixtures/violations/cases/`. The files are read when the test
   runs: no C++ and no CMake change, and ctest sees the file without a rebuild.
3. If the constraint needs data the instance lacks, extend `instance.json` additively (new
   entities; leave the existing ones as they are) and say so in the ticket.

`ViolationInjection.EveryHardConstraintOfTheSetHasACase` fails, naming the tag, when a hard
constraint of the set has no case file, so step 2 cannot be forgotten. It reads the constraint set
itself; the injection suite does not include `hard_constraint.hpp` (see "The boundary").

The cases compare tag and scene only. What the user reads (day, actor, location) is pinned by
`Validator.ExplainsEachViolationInPlainLanguage` and `explain_test.cpp`. Behaviour the cases cannot
express (several actors or several dependencies of one scene, the order of a reversed constraint
set, refusals) is in `validator_test.cpp`.

Tests: `tests/validator/` (fixture, hand-calculated cases, agreement, violation injection,
explanation text, `tests/cli/` for the validate command) and
`tools/test_check_validator_boundary.py`.
