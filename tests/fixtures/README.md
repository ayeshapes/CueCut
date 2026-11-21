# fixtures

Static input files for tests. Locate them at runtime with
`cuecut::testing::fixture_path("name")` from `tests/support/fixtures.hpp`;
never hard-code paths or rely on the working directory.
