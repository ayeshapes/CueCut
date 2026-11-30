# The show command (`cli/show/`, ticket X-01)

```
cuecut show <schedule.json> [--instance <instance.json>] [--color]
```

Prints a schedule as text, day by day. `cli/show/` (library `cuecut_cli_show`, entry point
`cuecut::cli::run_show`). **Formatting only:** it reads files and prints what they say. It has no
scheduling logic, runs no validator, changes nothing in the engine, and links only the engine (the
instance loader and data model) and the validator (`explain::day_text`, so a day number is made in one
place).

## Output

Per day, in day order, a blank line between days:

```
Day 2 (2026-03-03)
  09:00-10:00  S3 at LOC1 with A_STOP
  11:00-12:00  S1 at LOC1 with A_AVAIL  [locked]
```

- **Header:** `Day N`, N from 1 (DayIdx 0 is day 1; `explain::day_text`, validator.md), then ` (date)` when
  the file gives a date for that day.
- **Slot line:** `HH:MM-HH:MM`, two spaces, the scene's external id; with an instance, ` at <location id>`
  and ` with <actor ids, comma separated>` (` with no actors` when there are none); `  [locked]` when
  the slot is locked. Slots are in the file's order.
- **Empty day:** `  (no scenes)`. **No days at all:** `The schedule has no days.`
- **Times:** `minutes / 60` and `minutes % 60`, two digits each, integer arithmetic. Hours are not wrapped
  at 24: 1530 is `25:30`. A negative value prints with a leading `-`.
- **Violations**, only when the file has a validator result, after a blank line: `The schedule is valid.`
  for none, else `The schedule has N violation(s):` and one `  - <message>` line each, the same wording
  and order as `cuecut validate` text output. The message is printed as given: it already is the M4-29
  template text. Tags, scene ids and counts of the result are not printed.
- **Money:** a schedule file carries none, so none is shown. If a later ticket adds cost to the file,
  it is formatted from integer minor units, never through floating point.
- **Colour:** none. With `--color`: the day header in bold, `[locked]` in yellow, violation lines in red
  (ANSI SGR). Removing the escape sequences gives the plain output.

Names are ids: the engine model carries no display names yet (validator.md, "Names are not wired
yet"), so actors and locations are printed by external id.

## Input

The schedule file is the one `cuecut validate` reads (validator.md, "Schedule file"). `show` reads these
keys, and ignores the rest:

| Key | Meaning |
|-----|---------|
| `days` | required. One array per day; each slot `{ "scene": id, "start": minutes, "end": minutes }`. |
| `days[][].locked` | optional boolean, default `false`. Printed as `[locked]`. |
| `dates` | optional. One entry per day: a string or `null`. Printed verbatim; no calendar arithmetic. The instance holds only `day_zero_weekday`, so `show` cannot derive a date. |
| `validator` | optional. An object with a `violations` array whose entries have a `message` string: the shape of `cuecut validate --format json`, so its output can be embedded as is. |

With `--instance`, the file must be that instance's: the same number of days, and only scenes it has
(otherwise exit 1). Without it, only the file's own facts are printed. `show` does not check that
`start <= end`, that slots do not overlap, or whether the schedule is valid; that is the validator's.

## Exit codes and errors

The codes are the CLI's (`cli/README.md`, "Exit codes"); `show` returns these:

| Exit code | Meaning |
|-----------|---------|
| 0 | printed, **including** a schedule whose validator result lists violations (`show` does not judge) |
| 1 | bad input: wrong arguments, a file that cannot be read (or is a directory), JSON that does not parse, a wrong shape, an instance the loader refuses as malformed, or a schedule that is not that instance's |
| 2 | the `--instance` file is well formed but infeasible (the loader's `Infeasible`: a scene with no feasible day, a dependency cycle). `show` never returns 2 for a schedule: it does not check one |
| 3 | internal error: an exception escaped the command (set by the dispatcher, `cuecut::cli::run_cli`) |
| 4 | reserved for cancellation; never returned |

The code follows the engine's `StatusCode` of the failure, not its message. On a non-zero code stdout is
empty and stderr holds `cuecut show: <what is wrong>`; a usage error adds the usage line.

## Deterministic

The output is a function of the files' contents and the flags: no time, no random, no environment, no
unordered container. `ShowCommand.TheSameInputGivesByteIdenticalOutput` runs each case three times and compares bytes; `Cli.TheSameInputGivesByteIdenticalOutputOnTwoRuns` and the process test `CliProcess.*` do the same through the dispatcher and the real executable.

## Tests

`tests/cli/show_command_test.cpp` (suite `ShowCommand`). Golden files are in `tests/fixtures/show/`;
the expected text of each is worked out by hand in the comment above its test:

| Golden | Input | Covers |
|--------|-------|--------|
| `known_good.golden.txt` | `violations/cases/known_good.json` with `violations/instance.json` | the sample production |
| `empty.golden.txt` | `empty.json` | a schedule with no scenes |
| `violations.golden.txt` | `violations.json` with `violations/instance.json` | dates, a locked slot, a violation |

The same three goldens are checked against the real executable by `tests/cli/cuecut_process_test.py`
(ctest `CliProcess.ExitCodesGoldenFilesAndStableOutput`), which also runs each exit code.
