#pragma once

#include <exception>
#include <optional>
#include <type_traits>
#include <utility>

#include "cuecut/engine/status.hpp"

namespace cuecut::engine {

// Either a value of type T or an error Status. Usable without exceptions.
//
//   Result<int> f() { if (bad) return Status::error(...); return 42; }
//   const Result<int> r = f();
//   if (!r.ok()) return r.status();
//   use(r.value());
//
// Calling value() on an error Result is a programming error and terminates
// the process; always check ok() first.
template <typename T>
class [[nodiscard]] Result {
    static_assert(std::is_nothrow_move_constructible_v<T>,
                  "Result<T> requires a nothrow-move-constructible T");

public:
    // Success.
    Result(T value) : value_(std::move(value)) {}

    // Failure. An OK Status is not a failure: it is replaced by an Internal error.
    Result(Status status) : status_(std::move(status)) {
        if (status_.ok()) {
            status_ = Status::error(StatusCode::Internal, "Result constructed from an OK Status");
        }
    }

    [[nodiscard]] bool ok() const noexcept { return value_.has_value(); }

    // The OK status when this holds a value, otherwise the error.
    [[nodiscard]] const Status& status() const noexcept { return status_; }

    [[nodiscard]] T& value() & noexcept {
        if (!value_.has_value()) {
            std::terminate();
        }
        return *value_;
    }
    [[nodiscard]] const T& value() const& noexcept {
        if (!value_.has_value()) {
            std::terminate();
        }
        return *value_;
    }
    [[nodiscard]] T&& value() && noexcept {
        if (!value_.has_value()) {
            std::terminate();
        }
        return *std::move(value_);
    }

    [[nodiscard]] T value_or(T fallback) const& {
        return value_.has_value() ? *value_ : std::move(fallback);
    }

private:
    Status status_;
    std::optional<T> value_;
};

}  // namespace cuecut::engine
