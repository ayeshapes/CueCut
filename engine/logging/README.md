# engine/logging (target `cuecut_logging`)

**Responsibility:** the spdlog implementation of the engine's abstract `Logger`
interface, plus a small factory the API and CLI use to configure logging
(level, pattern, console and file sinks).

**Why it is separate from `cuecut_engine`:** the engine target may link only
nlohmann/json. This target depends on the engine; the engine never depends on it.

**Allowed dependencies:** cuecut_engine, spdlog, the C++ standard library.
**Used by:** api, cli, tests.
