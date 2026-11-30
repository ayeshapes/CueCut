# engine

**Responsibility:** the C++20 scheduling engine library: domain model (scenes,
actors, locations, holds, company moves), schedule construction and
optimization, and the independent validator.

**Rules:** pure library. No network, database or file I/O. No exceptions across
its boundary (Status/Result type). Deterministic for fixed input, profile and seed.

**Allowed dependencies:** the C++ standard library and nlohmann/json only (the CMake
configure step fails if the `cuecut_engine` target links anything else).
Logging goes through the abstract `Logger` in `logger.hpp`, injected by the caller. The spdlog
implementation is a separate target, `cuecut_logging`, in `engine/logging/`; it depends on the
engine, never the reverse.

**Validator:** `cuecut_validator` in `engine/validator/` is a separate target that judges a schedule
and shares no code with the search. It links only `cuecut_engine` and a CI grep keeps search headers out
(`docs/specs/validator.md`, ADR 0008).

**Errors:** `Status` and `Result<T>`; no exceptions across the boundary. See `docs/specs/errors.md`.

**Must not depend on:** api, importer, cli, tests, web, PostgreSQL.
