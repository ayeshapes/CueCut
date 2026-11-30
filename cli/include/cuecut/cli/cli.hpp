#pragma once

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace cuecut::cli {

// One subcommand: its name and the function that runs it. `args` are the arguments after the
// command's name.
struct Command {
    std::string name;
    std::function<int(const std::vector<std::string>& args, std::ostream& out, std::ostream& err)>
        run;
};

// The commands `cuecut` ships: validate, show.
[[nodiscard]] std::vector<Command> default_commands();

// cuecut <command> [arguments]   |   cuecut --help
//
// `args` are the arguments after the program name. Looks the command up in `commands` and runs
// it. No command, or one that does not exist: usage on `err`, exit 1. --help or -h: usage on
// `out`, exit 0. An exception that escapes a command is a bug: one line on `err`, exit 3, so a
// crash never looks like bad input. Never returns 4 (reserved for cancellation).
int run_cli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err,
            const std::vector<Command>& commands);

// run_cli with default_commands().
int run_cli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err);

}  // namespace cuecut::cli
