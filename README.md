# CueCut

[![CI](https://github.com/ayeshapes/cuecut/actions/workflows/ci.yml/badge.svg)](https://github.com/ayeshapes/cuecut/actions/workflows/ci.yml)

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
- **tools/**: small developer scripts (for example benchmark JSON to CSV).
- **docs/**: specifications (`docs/specs`) and architecture decision records (`docs/adr`).

### Non-negotiable rules

- Money is integer minor units. Time is integer minutes plus day indices. No floating point in cost or time code.
- Hard constraints are never relaxed silently. Every returned schedule passes the independent validator.
- Results are deterministic for a fixed input, profile and seed.
- No exceptions cross the engine boundary; use the project Status/Result type.
- C++20, warnings as errors, sanitizer-clean, GoogleTest, nlohmann/json, spdlog.

## Build

Prerequisites: git, CMake 3.25+, a C++20 compiler, and
[vcpkg](https://github.com/microsoft/vcpkg). One-time vcpkg setup:

```
git clone https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh          # Windows: bootstrap-vcpkg.bat
export VCPKG_ROOT=~/vcpkg           # Windows: set the VCPKG_ROOT environment variable
```

Then one command configures the project and fetches and builds every dependency:

```
cmake --preset debug      # or: release
cmake --build --preset debug
```

Dependencies are declared in `vcpkg.json` and pinned to exact versions
(`builtin-baseline` plus `overrides`): GoogleTest 1.18.0, Google Benchmark
1.10.0, nlohmann/json 3.12.0, spdlog 1.17.0. To change a version, edit
`overrides` in `vcpkg.json`; never use a floating version.

Targets: `cuecut_engine` (static lib), `cuecut_validator` (independent validator, links only the engine), `cuecut_importer` (lib), `cuecut_api`
(exe), `cuecut_cli` (exe), `cuecut_tests` (test exe). Link direction is
enforced by the targets: cli/api/importer/tests -> engine, never the reverse.
The engine links only nlohmann/json.

## Docker

A `v*` tag publishes the CLI as a container image, `ghcr.io/ayeshapes/cuecut:<tag>` and `:latest`. The
image entrypoint is `cuecut`, and `tests/fixtures` is at `/fixtures`:

```
docker run --rm ghcr.io/ayeshapes/cuecut:latest validate /fixtures/sample.json /fixtures/sample-schedule.json
```

Exit codes and the other commands: `cli/README.md`. Build it yourself with `docker build -t cuecut .`.

## Test

```
ctest --preset debug
```

Benchmarks (never run by ctest; see `docs/specs/benchmarks.md`):

```
cmake --preset release && cmake --build --preset bench   # JSON and CSV in build/release/bench
```

Memory and undefined-behaviour checks (AddressSanitizer + UBSan):

```
cmake --preset debug-asan && cmake --build --preset debug-asan && ctest --preset debug-asan
```

Formatting uses the committed `.clang-format` (LLVM 18); static analysis uses
`.clang-tidy`, with the disabled checks documented in that file. CI runs the
sanitizer build, a format check, and clang-tidy on changed files.

Tests use GoogleTest and live in `tests/`. Naming convention and fixtures: `docs/specs/testing.md`.

## Contributing

See `CONTRIBUTING.md` for branch naming, commit format, review expectations and the
definition of done. Pull requests use `.github/pull_request_template.md`.

## Repository layout

| Path | Owner |
|------|-------|
| engine/, cli/, tests/, tools/ | Dev A |
| api/, importer/, web/ | Dev B |
