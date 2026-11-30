#include "cuecut/cli/validate_command.hpp"

#include <cstddef>
#include <ostream>
#include <string>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"
#include "cuecut/cli/file_io.hpp"
#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "cuecut/engine/schedule.hpp"
#include "cuecut/validator/validator.hpp"
#include "render.hpp"
#include "schedule_reader.hpp"
#include "standard_constraints.hpp"

namespace cuecut::cli {

namespace {

constexpr const char* kUsage =
    "usage: cuecut validate <instance.json> <schedule.json> [--format text|json]";

enum class Format { Text, Json };

struct Options {
    std::string instance_path;
    std::string schedule_path;
    Format format = Format::Text;
};

// Fills `options`; returns what is wrong with the arguments, or an empty string.
std::string parse_options(const std::vector<std::string>& args, Options& options) {
    std::vector<std::string> files;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--format") {
            if (i + 1 == args.size()) {
                return "--format needs a value: text or json";
            }
            const std::string& value = args[++i];
            if (value == "text") {
                options.format = Format::Text;
            } else if (value == "json") {
                options.format = Format::Json;
            } else {
                return "unknown format '" + value + "': use text or json";
            }
        } else if (arg.size() > 1 && arg.front() == '-') {
            return "unknown option '" + arg + "'";
        } else {
            files.push_back(arg);
        }
    }
    if (files.size() != 2) {
        return "expected an instance file and a schedule file";
    }
    options.instance_path = files[0];
    options.schedule_path = files[1];
    return {};
}

// One line on stderr, naming the command; returns `code`.
int fail(std::ostream& err, int code, const std::string& message) {
    err << "cuecut validate: " << message << '\n';
    return code;
}

}  // namespace

int run_validate(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    Options options;
    const std::string usage_problem = parse_options(args, options);
    if (!usage_problem.empty()) {
        err << "cuecut validate: " << usage_problem << '\n' << kUsage << '\n';
        return kExitBadInput;
    }

    std::string instance_text;
    if (!read_file(options.instance_path, instance_text)) {
        return fail(err, kExitBadInput, "cannot read " + options.instance_path);
    }
    std::string schedule_text;
    if (!read_file(options.schedule_path, schedule_text)) {
        return fail(err, kExitBadInput, "cannot read " + options.schedule_path);
    }

    engine::Result<engine::ProblemInstance> problem = engine::load_instance_json(instance_text);
    if (!problem.ok()) {
        // By code: a malformed instance is bad input (1); a well-formed one that no schedule can
        // satisfy (Infeasible) is an answer, not a mistake (2).
        return fail(err, exit_code_for(problem.status()),
                    options.instance_path + ": " + problem.status().to_string());
    }
    engine::Result<engine::Schedule> schedule = read_schedule(problem.value(), schedule_text);
    if (!schedule.ok()) {
        return fail(err, exit_code_for(schedule.status()),
                    options.schedule_path + ": " + schedule.status().to_string());
    }
    engine::Result<engine::ConstraintSet> constraints = standard_constraints();
    if (!constraints.ok()) {
        // Fixed set, no user input: a failure here is a bug in CueCut.
        return fail(err, kExitInternal, "internal error: " + constraints.status().to_string());
    }

    engine::Result<std::vector<validator::Violation>> found =
        validator::validate(problem.value(), constraints.value(), schedule.value());
    if (!found.ok()) {
        // Both inputs were checked above, so the validator refusing them is a bug in CueCut.
        return fail(err, kExitInternal, "internal error: " + found.status().to_string());
    }

    out << (options.format == Format::Json ? render_json(found.value())
                                           : render_text(found.value()));
    return found.value().empty() ? kExitValid : kExitViolations;
}

}  // namespace cuecut::cli
