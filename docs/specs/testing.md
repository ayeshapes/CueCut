# Testing

## Framework

GoogleTest, built into the single executable `cuecut_tests`. Each test case is
registered with ctest through `gtest_discover_tests`, so `ctest` lists and runs
every case individually.

## Naming convention

- **Suite name** is the class or function under test, in the name's CamelCase
  form: `IdMap`, `FixturePath`, `EngineLibraryName`.
- **Test name** states the behaviour being checked, as a verb phrase:
  `RejectsDuplicateIds`, `ResolvesAnExistingFixtureFile`.
- Together they read as a sentence: `IdMap.RejectsDuplicateIds`.
- Suite names are unique per area: if two modules would use the same suite name,
  prefix the suite with the module (`EngineLibraryName`, `ImporterLibraryName`).
- Do not use underscores in suite or test names (GoogleTest reserves them).
- Do not name tests after tickets or implementation steps (`Test1`, `M2_04`).

## File layout

- `tests/<module>/<unit>_test.cpp` tests one unit of a module (`tests/engine/`, `tests/importer/`).
- `tests/support/` holds shared test helpers and their own tests.
- `tests/fixtures/` holds static input files.
- Add each new test file to `tests/CMakeLists.txt`.

## Fixtures

Use `cuecut::testing::fixture_path("relative/name")` from
`tests/support/fixtures.hpp`. The fixtures directory is baked in at build time
from the source tree, so tests do not depend on the working directory.

## Rules

- Write the test with, or before, the code it covers.
- Tests must be deterministic: no wall-clock time, no unseeded randomness.
- Money in tests is integer minor units; time is integer minutes plus day indices.

## Running

```
ctest --preset debug
```

A failing test makes ctest return non-zero.
