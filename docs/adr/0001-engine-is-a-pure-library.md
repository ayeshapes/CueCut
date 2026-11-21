# 0001. The engine is a pure library with no I/O

- **Status:** Accepted
- **Date:** 2026-11-22
- **Tickets:** M0-01, M0-02, M0-09

## Context

CueCut has four layers: frontend, C++ API, C++ scheduling engine, PostgreSQL.
The engine must also run alone through the CLI. Results must be deterministic,
tests must be fast and sanitizer-clean, and the API owns persistence. Any I/O
inside the engine makes it harder to reproduce a result from its inputs.

## Decision

The `cuecut_engine` library performs no network, database or file I/O. It also
does not read the wall clock, environment variables or process arguments.

- Input arrives as in-memory problem objects; output is returned as values.
  Parsing JSON from a string with nlohmann/json is allowed; opening files is not.
- Logging goes through an abstract `Logger` interface implemented by the caller
  (see `docs/specs/errors.md`). The engine never touches spdlog or a global logger.
- The engine target may link only nlohmann/json. CMake fails the configure
  step if anything else is added.
- The API loads data from PostgreSQL, calls the engine, validates the result and
  stores it. The CLI does the same with files.

## Alternatives considered

- **Engine calls a repository interface** (ports and adapters) to load and save
  data. Rejected: hidden I/O during a solve, results depend on repository
  timing and state, and tests need fakes for every port.
- **Engine reads and writes JSON files itself**, as a CLI convenience.
  Rejected: duplicates the CLI's job and puts the filesystem in the engine's tests.
- **Engine as a separate service with its own database access.** Rejected:
  adds a network hop and a second owner of persistence for no current need.

## Consequences

### Benefits

- Same input, profile and seed give the same output in the API, the CLI and tests.
- Unit tests need no database, files or network. Sanitizer and fuzz runs are simple.
- The dependency direction (API and CLI to engine) is enforced by the build.

### Trade-offs we accept

- The caller loads the whole problem into memory before solving; there is no
  streaming. Revisit if a realistic production no longer fits in memory.
- The API and CLI each map their data (database rows, files) to engine types,
  so some mapping code exists twice.
- Progress reporting and cancellation need explicit caller-supplied callbacks
  or tokens; none exist yet.
