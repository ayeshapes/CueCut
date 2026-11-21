# engine

**Responsibility:** the C++20 scheduling engine library: domain model (scenes,
actors, locations, holds, company moves), schedule construction and
optimization, and the independent validator.

**Rules:** pure library. No network, database or file I/O. No exceptions across
its boundary (Status/Result type). Deterministic for fixed input, profile and seed.

**Allowed dependencies:** the C++ standard library and nlohmann/json only.
Logging, if needed, goes through an interface injected by the caller (not spdlog directly).

**Must not depend on:** api, importer, cli, tests, web, PostgreSQL.
