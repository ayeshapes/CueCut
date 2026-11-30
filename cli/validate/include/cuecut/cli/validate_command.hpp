#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"

namespace cuecut::cli {

// Exit codes of `cuecut validate` (cli/README.md, "Exit codes"; the constants are in
// cuecut/cli/exit_codes.hpp). 0 valid; 1 bad input; 2 a hard constraint is violated or the instance
// is infeasible; 3 internal error (also set by the dispatcher). 4 is reserved and never returned.
inline constexpr int kExitValid = kExitOk;
inline constexpr int kExitViolations = kExitInfeasible;

// cuecut validate <instance.json> <schedule.json> [--format text|json]
//
// `args` are the arguments after the word "validate". The answer goes to `out`, any problem with
// the input to `err`. Output is a pure function of the two files and the format: the same input
// gives the same bytes. Returns the exit code.
int run_validate(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

}  // namespace cuecut::cli
