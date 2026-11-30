#pragma once

#include "cuecut/engine/status.hpp"

namespace cuecut::cli {

// Process exit codes of every `cuecut` command (cli/README.md, "Exit codes"). The numbers are
// a public contract: scripts branch on them. Never renumber or reuse one.
inline constexpr int kExitOk = 0;          // done; for `validate`, the schedule is valid
inline constexpr int kExitBadInput = 1;    // wrong usage, unreadable file, bad JSON or shape
inline constexpr int kExitInfeasible = 2;  // a hard constraint is violated, or no schedule exists
inline constexpr int kExitInternal = 3;    // a bug in CueCut: not the caller's fault
inline constexpr int kExitCancelled = 4;   // reserved: nothing can be cancelled yet; never returned

// The exit code for a failed engine Status, chosen by its code, never by its message
// (docs/specs/errors.md, rule 3):
//   InvalidArgument, NotFound, AlreadyExists, IoError -> 1  (the input is wrong)
//   ConstraintViolation, Infeasible                  -> 2  (the input is fine, the answer is "no")
//   Internal, and any value outside the enum         -> 3
// An OK status maps to 0.
[[nodiscard]] inline int exit_code_for(const engine::Status& status) noexcept {
    switch (status.code()) {
        case engine::StatusCode::Ok:
            return kExitOk;
        case engine::StatusCode::InvalidArgument:
        case engine::StatusCode::NotFound:
        case engine::StatusCode::AlreadyExists:
        case engine::StatusCode::IoError:
            return kExitBadInput;
        case engine::StatusCode::ConstraintViolation:
        case engine::StatusCode::Infeasible:
            return kExitInfeasible;
        case engine::StatusCode::Internal:
            return kExitInternal;
    }
    return kExitInternal;
}

}  // namespace cuecut::cli
