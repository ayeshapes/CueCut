# cli

**Responsibility:** command-line front end that runs the engine standalone,
without the API or a database. Reads input and writes output as JSON files or streams.

**Allowed dependencies:** engine, importer, the C++ standard library, nlohmann/json, spdlog.

**Must not depend on:** api, web, PostgreSQL.

## Usage

The executable is `cuecut` (CMake target `cuecut_cli`, built to `build/<preset>/cli/cuecut`).

```
cuecut <command> [arguments]
cuecut --help
```

| Command | Ticket | What it does | Spec |
|---------|--------|--------------|------|
| `cuecut validate <instance.json> <schedule.json> [--format text\|json]` | M5-12 | Checks a schedule against the instance's hard constraints with the independent validator | `docs/specs/validator.md` |
| `cuecut show <schedule.json> [--instance <instance.json>] [--color]` | X-01 | Prints a schedule as text, day by day | `docs/specs/show.md` |

Both commands read files, write their answer to stdout and anything wrong with the input to stderr.
Nothing is read from stdin and nothing is written to disk.

### validate

```
$ cuecut validate tests/fixtures/violations/instance.json tests/fixtures/violations/cases/availability_actor.json
The schedule has 1 violation:
  - Scene S1 is on day 2, but actor A_AVAIL is not available that day.
$ echo $?
2
```

`--format json` prints `{"valid", "violation_count", "violations": [{"message", "scene", "tag"}]}`.
That output can be embedded in a schedule file under `"validator"`, and `show` then prints it.

### show

```
$ cuecut show tests/fixtures/show/violations.json --instance tests/fixtures/violations/instance.json
Day 1 (2026-03-02)
  09:00-10:00  S5 at LOC1 with A_FREE  [locked]
  10:00-11:00  S6 at LOC1 with A_FREE
...
The schedule has 1 violation:
  - Scene S1 is on day 2, but actor A_AVAIL is not available that day.
```

- Each day: `Day N` (from 1) and ` (date)` when the file gives one, then one line per scene: start and
  end time, scene id, and with `--instance` the location and the actors, and `[locked]` for a locked slot.
- Violations follow, in plain language, when the schedule file carries a `"validator"` result. `show`
  does not run the validator itself; run `cuecut validate --format json` and put its output in the file.
- No colour unless `--color` is given (bold day headers, yellow `[locked]`, red violations). Without the
  flag the output never contains an escape sequence, so it is safe to redirect or diff.

## Exit codes

The same for every command. They are a public contract: scripts may branch on them.

| Code | Meaning | Examples |
|-----:|---------|----------|
| 0 | Success. For `validate`: the schedule is valid. For `show`: the schedule was printed, even if it lists violations (`show` formats, it does not judge). | |
| 1 | Bad input. The files or arguments are wrong. | wrong or missing arguments, unknown command or option, a file that cannot be read (or is a directory), JSON that does not parse, a wrong shape (no `days`, minutes that are not whole numbers), a schedule that is not that instance's (other number of days, unknown scene, a scene placed twice) |
| 2 | The answer is "no". The input is fine. | `validate`: the schedule breaks one or more hard constraints. `validate` and `show --instance`: the instance is well formed but infeasible (a scene with no feasible day, a dependency cycle) |
| 3 | Internal error. A bug in CueCut, not the caller's mistake. | an exception escaping a command; the validator refusing input the command already checked |
| 4 | Cancelled. **Reserved**; no command returns it yet. | |

On every non-zero code stdout is empty, except `validate` with 2 for violations, whose report is on
stdout. Anything else is one `cuecut <command>: <what is wrong>` line on stderr (a usage error adds the
usage text).

The code comes from the engine's `StatusCode`, never from message text (`docs/specs/errors.md`, rule 3):
`InvalidArgument`, `NotFound`, `AlreadyExists`, `IoError` give 1; `ConstraintViolation` and `Infeasible`
give 2; `Internal` and any unknown code give 3. The mapping is `exit_code_for` in
`cli/common/include/cuecut/cli/exit_codes.hpp`.

## Deterministic output

The same input always gives the same bytes on stdout and stderr, and the same exit code: output is a
function of the files and the flags only (no time, randomness, environment or unordered container).

## Layout

| Path | Contents |
|------|----------|
| `src/main.cpp` | `main`: forwards `argv` to `run_cli`; no logic |
| `src/cli.cpp`, `include/cuecut/cli/cli.hpp` | `run_cli`: picks the command, turns an escaping exception into exit 3 |
| `common/` | `exit_codes.hpp` (the codes and `exit_code_for`), `read_file` |
| `validate/` | the `validate` command (library `cuecut_cli_validate`) |
| `show/` | the `show` command (library `cuecut_cli_show`) |

The commands are libraries so the tests can call them in process. They contain no scheduling logic.

## Tests

- `tests/cli/cli_test.cpp`: each exit code through the dispatcher (3 with an injected command that
  throws), the status-to-exit-code mapping, that 4 is never returned, byte-identical output on two runs.
- `tests/cli/show_command_test.cpp`: golden files for a known-good schedule, an empty schedule and a
  schedule with violations (`tests/fixtures/show/`), colour, bad input, determinism.
- `tests/cli/validate_command_test.cpp`: `validate` exit codes and output.
- `tests/cli/cuecut_process_test.py` (ctest `CliProcess.*`): the real `cuecut` executable: process
  exit codes, the same golden files, identical output on two runs.
