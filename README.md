# CueCut

CueCut is a production scheduling and optimization platform for film and TV.
It builds shooting schedules from scenes, actors, locations, holds and company
moves, and keeps every hard constraint intact.

## Architecture

Four layers with one-way dependencies:

```
Next.js frontend (web/)
        |
        v
C++ REST API layer (api/)          <- owns persistence
        |
        v
C++20 scheduling engine (engine/)  <- pure library
        |
        v
PostgreSQL
```

- **web/**: TypeScript, Next.js, React, Tailwind. Money is always formatted from integer minor units.
- **api/**: REST endpoints and all database access. Calls the engine as a library.
- **engine/**: scheduling and validation. No network, database or file I/O. Also runs standalone through `cli/`.
- **importer/**: reads external production data into engine domain types.
- **cli/**: command-line front end to the engine.
- **tests/**: GoogleTest suites.
- **docs/**: specifications (`docs/specs`) and architecture decision records (`docs/adr`).

### Non-negotiable rules

- Money is integer minor units. Time is integer minutes plus day indices. No floating point in cost or time code.
- Hard constraints are never relaxed silently. Every returned schedule passes the independent validator.
- Results are deterministic for a fixed input, profile and seed.
- No exceptions cross the engine boundary; use the project Status/Result type.
- C++20, warnings as errors, sanitizer-clean, GoogleTest, nlohmann/json, spdlog.

## Build

Requires CMake 3.25+, a C++20 compiler, and network access on first configure
(nlohmann/json and GoogleTest are fetched at pinned versions).

```
cmake --preset debug      # or: release
cmake --build --preset debug
```

Targets: `cuecut_engine` (static lib), `cuecut_importer` (lib), `cuecut_api`
(exe), `cuecut_cli` (exe), `cuecut_tests` (test exe). Link direction is
enforced by the targets: cli/api/importer/tests -> engine, never the reverse.
The engine links only nlohmann/json.

## Test

```
ctest --preset debug
```

Tests use GoogleTest and live in `tests/`.

## Repository layout

| Path | Owner |
|------|-------|
| engine/, cli/, tests/ | Dev A |
| api/, importer/, web/ | Dev B |
