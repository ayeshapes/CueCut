# importer

**Responsibility:** read external production data (for example script
breakdowns and availability sheets) and convert it into engine domain types.

**Allowed dependencies:** engine, the C++ standard library, nlohmann/json, spdlog. File I/O is allowed here.

**Must not depend on:** api, cli, web. Does not access the database; persistence belongs to api.
