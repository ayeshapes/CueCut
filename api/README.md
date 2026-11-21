# api

**Responsibility:** the C++ REST API layer. Owns persistence (PostgreSQL),
request validation, and calls into the engine. Every schedule it returns must
have passed the engine validator.

**Allowed dependencies:** engine, importer, the C++ standard library, nlohmann/json,
spdlog, a PostgreSQL client library, and an HTTP server library (to be chosen by an ADR).

**Must not depend on:** cli, web.
