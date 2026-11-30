#pragma once

#include <iosfwd>
#include <string>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"

namespace cuecut::cli {

// Exit codes of `cuecut show` (cli/README.md, "Exit codes"). A schedule that carries violations is
// still printed and still exits 0: `show` formats a result, it does not judge. 1 is bad input; 2 is
// returned only when the --instance file is infeasible; 3 is an internal error (set by the
// dispatcher); 4 is reserved and never returned.
inline constexpr int kShowExitOk = kExitOk;
inline constexpr int kShowExitBadInput = kExitBadInput;

// cuecut show <schedule.json> [--instance <instance.json>] [--color]
//
// `args` are the arguments after the word "show". The text goes to `out`, any problem with the
// input to `err`. Output is a pure function of the files and the flags: the same input gives the
// same bytes. No ANSI colour unless --color is given. Returns the exit code.
int run_show(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

}  // namespace cuecut::cli
