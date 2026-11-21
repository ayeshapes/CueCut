# cli

**Responsibility:** command-line front end that runs the engine standalone,
without the API or a database. Reads input and writes output as JSON files or streams.

**Allowed dependencies:** engine, importer, the C++ standard library, nlohmann/json, spdlog.

**Must not depend on:** api, web, PostgreSQL.
