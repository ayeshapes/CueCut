# Errors and logging

Applies to `engine/` (the rules are binding) and, for the Status type, to the
API, importer and CLI (which use the same `Status` and `Result<T>`).

## The rules

1. **No exception may cross the engine boundary.** Every public engine function
   reports failure through `Status` or `Result<T>` and is declared `noexcept`.
   Calling the engine never needs a `try`/`catch`.
2. **Error codes are stable.** A `StatusCode`'s numeric value and its
   `code_name()` string are a public contract used by the API, the CLI and stored
   data. Never renumber, rename, reuse or remove a code. New codes are added at
   the end with the next number. `StatusCode.NumericValuesAreStable` pins the current values; a
   failing test there means a contract was broken.
3. **Messages are not stable.** `message` and `context` are for humans and logs.
   Callers must branch on `code`, never on message text.
4. **Failures are never silent.** A function that cannot do its job returns an
   error; it does not return a default, clamp or relax a hard constraint.
5. **Out of memory is fatal.** Allocation failure terminates the process
   (a `noexcept` function that throws calls `std::terminate`); it is not
   translated into a `Status`.
6. **Contract violations terminate.** Calling `Result::value()` on an error
   `Result` is a programming error and terminates. Check `ok()` first.

## Types (`cuecut/engine/status.hpp`, `result.hpp`)

- `Status`: a `StatusCode`, a message, and an optional context string (what or
  where, for example `"scene 12"`). Default-constructed means OK. Marked
  `[[nodiscard]]`, so an ignored `Status` is a compile error under `-Werror`.
- `Result<T>`: a `T` or an error `Status`. `ok()`, `status()`, `value()`,
  `value_or()`. `T` must be nothrow-move-constructible. Constructing a
  `Result` from an OK `Status` is a bug and becomes an `Internal` error.

| Code | Value | Name | Meaning |
|------|------:|------|---------|
| `Ok` | 0 | `OK` | success |
| `InvalidArgument` | 1 | `INVALID_ARGUMENT` | the caller passed bad input |
| `NotFound` | 2 | `NOT_FOUND` | a referenced scene, actor or location does not exist |
| `AlreadyExists` | 3 | `ALREADY_EXISTS` | duplicate id |
| `ConstraintViolation` | 4 | `CONSTRAINT_VIOLATION` | a hard constraint is violated |
| `Infeasible` | 5 | `INFEASIBLE` | no schedule satisfies the hard constraints |
| `Internal` | 6 | `INTERNAL` | a bug or broken invariant in CueCut |
| `IoError` | 7 | `IO_ERROR` | never returned by the engine; importer, API and CLI only |

## Pattern

`add_minutes` in `cuecut/engine/time_model.hpp` is the reference sample: check the
input, compute in a wider type so nothing wraps, and return a `Status` or a value.
It never throws.

```cpp
Result<Minute> add_minutes(Minute from, std::int32_t delta) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(from.value()) + delta;
    if (!from.valid() || sum < 0 || sum > kMinutesPerDay) {
        return Status::error(
            StatusCode::InvalidArgument,
            "minute arithmetic must start from a valid minute and stay within 0..1440",
            "minute=" + std::to_string(from.value()) + ", delta=" + std::to_string(delta));
    }
    return Minute{static_cast<Minute::ValueType>(sum)};  // success: a value
}
```

Callers propagate with `if (!r.ok()) return r.status();`.

### Calling code that can throw

The standard library and third-party code may throw (`std::stoi`, `vector::at`,
`nlohmann::json::parse`, `std::bad_alloc`). Inside the engine, either use a
non-throwing form (`json::parse(text, nullptr, false)` then `is_discarded()`) or
catch at the point of the call and return a `Status`. Never let it propagate
out of a public function. The same applies to the spdlog factory, which
translates spdlog exceptions into `Status` (`make_spdlog_logger`).

## Logging

- The engine logs only through the abstract `cuecut::engine::Logger`
  (`logger.hpp`), passed in as a `Logger&`. There is no global logger, and the
  engine never includes spdlog or does I/O itself (ADR 0001).
- Check `logger.enabled(level)` before building an expensive message.
  `null_logger()` discards everything.
- The API and CLI configure logging with `cuecut_logging`
  (`engine/logging`, `cuecut/logging/spdlog_logger.hpp`): build a `LoggingConfig`
  (level, pattern, console on stderr, optional file), call `make_spdlog_logger`,
  check the returned `Result`, and pass the logger into the engine.
- `cuecut_logging` depends on the engine; the engine target never links spdlog.
  CMake fails the configure step if it does.
- Log messages are for operators, not for control flow. Errors are returned, not logged and ignored.
