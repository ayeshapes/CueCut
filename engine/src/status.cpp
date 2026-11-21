#include "cuecut/engine/status.hpp"

namespace cuecut::engine {

std::string_view code_name(StatusCode code) noexcept {
    switch (code) {
        case StatusCode::Ok:
            return "OK";
        case StatusCode::InvalidArgument:
            return "INVALID_ARGUMENT";
        case StatusCode::NotFound:
            return "NOT_FOUND";
        case StatusCode::AlreadyExists:
            return "ALREADY_EXISTS";
        case StatusCode::ConstraintViolation:
            return "CONSTRAINT_VIOLATION";
        case StatusCode::Infeasible:
            return "INFEASIBLE";
        case StatusCode::Internal:
            return "INTERNAL";
        case StatusCode::IoError:
            return "IO_ERROR";
    }
    return "UNKNOWN";
}

Status Status::error(StatusCode code, std::string message, std::optional<std::string> context) {
    if (code == StatusCode::Ok) {
        return Status{StatusCode::Internal, "Status::error called with StatusCode::Ok",
                      std::move(context)};
    }
    return Status{code, std::move(message), std::move(context)};
}

std::string Status::to_string() const {
    if (ok()) {
        return "OK";
    }
    std::string text{code_name(code_)};
    text += ": ";
    text += message_;
    if (context_.has_value()) {
        text += " (";
        text += *context_;
        text += ')';
    }
    return text;
}

}  // namespace cuecut::engine
