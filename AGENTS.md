# AGENTS.md: read this first, then read only what your task names

CueCut is a C++20 film/TV scheduling engine (see README.md for the architecture and the
non-negotiable rules). This file is the map. **Do not scan the whole repository.** Open the files
your task lists, plus the ones those files include. Everything else is out of scope.

## Where things live

| Path | What | Open it when |
|------|------|--------------|
| `engine/include/cuecut/engine/*.hpp`, `engine/src/*.cpp` | Pure engine library (no I/O) | your task changes the engine |
| `engine/validator/` | Independent validator. Must never include search code | your task touches validation |
| `cli/` | `cuecut validate`, `cuecut show` | your task adds or changes a command |
| `tests/engine`, `tests/validator`, `tests/cli` | GoogleTest suites | you add tests next to the code you change |
| `tests/fixtures/` | Sample JSON instances, schedules, golden files | a test needs a fixture; do not edit existing ones |
| `docs/specs/*.md` | One spec per area | you change that area; update its spec in the same change |
| `docs/adr/` | Decisions, numbered | you make a real design decision: add the next ADR |
| `api/`, `importer/` | Placeholders (`main.cpp` only, one library-name stub) | your task builds them |
| `web/` | Next.js app + mock API (`web/mock`) | your task is a frontend task; never needed for engine work |
| `tools/` | Small Python/bash dev scripts | never, unless named |

`web/`, `docs/adr/` and `tests/fixtures/` hold about a third of the files and are almost never needed.
Do not read `web/mock/package-lock.json`, `web/src/api/schema.d.ts` or `node_modules`.

## Current state (December 2026)

Done: build, CI, ADRs 0001-0016; time, schedule, graph, bitset, shortest-path, problem instance;
instance JSON v0 (draft); cost model (actor pay, hold, drop-and-pickup DP, location fees, company
moves, overtime, full `cost()`); hard constraints `Availability` (actor, location),
`ContractWindow`, `Dependencies`; independent validator; `cuecut validate` and `cuecut show`;
soft constraints (`ShootingDays`, `LocationGrouping`, `ActorIdleGaps`) with weights, ranks and the
five built-in profiles; schedule moves (`Relocate`, `Swap`) with exact inverses; web app against a
mock API (Production, Run, Results pages).

Not done (in build order): remaining hard constraints and the lock compiler, delta evaluation,
preprocessing, greedy generator, baseline optimizer, `cuecut optimize`, synthetic datasets and
benchmark harness, engine schema v0 freeze; then analysis (conflicts, alternatives, repair),
importer, API and PostgreSQL, the rest of the frontend, reports, hardening.

## Rules that decide whether a change is accepted

1. Money is integer minor units; time is integer minutes plus day indices. No floating point in
   cost or time code. Penalties are unitless points and are never added to money.
2. No exceptions across the engine boundary: return `Status` / `Result<T>`.
3. Deterministic for a fixed input, profile and seed.
4. Every schedule the engine returns must pass `cuecut_validator`. Hard constraints are never
   relaxed silently.
5. The validator target links only the engine data model and must not include search headers
   (`tools/check_validator_boundary.sh` enforces it).
6. Warnings are errors; formatting is `clang-format` (Google style, 100 columns); tests follow
   `docs/specs/testing.md`.

## Build and test

```
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
```

New `.cpp` files must be added to `engine/CMakeLists.txt` (or the matching target) and new test
files to `tests/CMakeLists.txt`.

## How to finish a task

Run the build and `ctest`, run `clang-format` on changed files, update the matching spec in
`docs/specs` and the table in `docs/README.md`, add an ADR only for a real decision, and list the
files you changed. Do not refactor files your task did not name.
