#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cuecut::engine {

// Stable error codes. The numeric values and the names returned by code_name()
// are part of the public contract (docs/specs/errors.md): never renumber,
// reuse or remove a value; add new codes at the end.
enum class StatusCode : std::uint8_t {
    Ok = 0,
    InvalidArgument = 1,      // the caller passed bad input
    NotFound = 2,             // a referenced scene, actor or location does not exist
    AlreadyExists = 3,        // a duplicate id
    ConstraintViolation = 4,  // a hard constraint is violated
    Infeasible = 5,           // no schedule satisfies the hard constraints
    Internal = 6,             // a bug or broken invariant in CueCut
    IoError = 7,              // never returned by the engine; used by importer, API, CLI
};

// Stable upper-snake name of a code, e.g. "INVALID_ARGUMENT". "UNKNOWN" for values outside the
// enum.
[[nodiscard]] std::string_view code_name(StatusCode code) noexcept;

// Outcome of an operation: a code, a human-readable message and optional context
// (where or on what it failed, e.g. "scene 12"). A default-constructed Status is OK.
class [[nodiscard]] Status {
public:
    Status() = default;

    // Builds an error. Passing StatusCode::Ok is a mistake and yields an Internal error.
    static Status error(StatusCode code, std::string message,
                        std::optional<std::string> context = std::nullopt);

    [[nodiscard]] bool ok() const noexcept { return code_ == StatusCode::Ok; }
    [[nodiscard]] StatusCode code() const noexcept { return code_; }
    [[nodiscard]] const std::string& message() const noexcept { return message_; }
    [[nodiscard]] const std::optional<std::string>& context() const noexcept { return context_; }

    // "CODE_NAME: message (context)"; "OK" for an OK status.
    [[nodiscard]] std::string to_string() const;

private:
    Status(StatusCode code, std::string message, std::optional<std::string> context)
        : code_(code), message_(std::move(message)), context_(std::move(context)) {}

    StatusCode code_ = StatusCode::Ok;
    std::string message_;
    std::optional<std::string> context_;
};

}  // namespace cuecut::engine
