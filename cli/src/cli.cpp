#include "cuecut/cli/cli.hpp"

#include <exception>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"
#include "cuecut/cli/show_command.hpp"
#include "cuecut/cli/validate_command.hpp"

namespace cuecut::cli {

namespace {

constexpr const char* kUsage =
    "usage: cuecut <command> [arguments]\n"
    "\n"
    "commands:\n"
    "  validate <instance.json> <schedule.json> [--format text|json]\n"
    "  show <schedule.json> [--instance <instance.json>] [--color]\n"
    "\n"
    "exit codes: 0 ok, 1 bad input, 2 hard constraint violated or instance infeasible,\n"
    "            3 internal error, 4 cancelled (reserved)\n";

}  // namespace

std::vector<Command> default_commands() {
    return {{"validate", run_validate}, {"show", run_show}};
}

int run_cli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err,
            const std::vector<Command>& commands) {
    if (args.empty()) {
        err << "cuecut: expected a command\n" << kUsage;
        return kExitBadInput;
    }
    if (args[0] == "--help" || args[0] == "-h") {
        out << kUsage;
        return kExitOk;
    }
    for (const Command& command : commands) {
        if (command.name != args[0]) {
            continue;
        }
        const std::vector<std::string> rest(args.begin() + 1, args.end());
        try {
            return command.run(rest, out, err);
        } catch (const std::exception& problem) {
            err << "cuecut " << command.name << ": internal error: " << problem.what() << '\n';
        } catch (...) {
            err << "cuecut " << command.name << ": internal error\n";
        }
        return kExitInternal;
    }
    err << "cuecut: unknown command '" << args[0] << "'\n" << kUsage;
    return kExitBadInput;
}

int run_cli(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    return run_cli(args, out, err, default_commands());
}

}  // namespace cuecut::cli
