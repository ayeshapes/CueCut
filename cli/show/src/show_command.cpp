#include "cuecut/cli/show_command.hpp"

#include <cstddef>
#include <optional>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "cuecut/cli/exit_codes.hpp"
#include "cuecut/cli/file_io.hpp"
#include "cuecut/engine/instance_json.hpp"
#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"
#include "show_render.hpp"
#include "show_view.hpp"

namespace cuecut::cli {

namespace {

constexpr const char* kUsage =
    "usage: cuecut show <schedule.json> [--instance <instance.json>] [--color]";

struct Options {
    std::string schedule_path;
    std::string instance_path;  // empty: no instance given
    bool color = false;
};

// Fills `options`; returns what is wrong with the arguments, or an empty string.
std::string parse_options(const std::vector<std::string>& args, Options& options) {
    std::vector<std::string> files;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--color") {
            options.color = true;
        } else if (arg == "--instance") {
            if (i + 1 == args.size()) {
                return "--instance needs a file";
            }
            options.instance_path = args[++i];
        } else if (arg.size() > 1 && arg.front() == '-') {
            return "unknown option '" + arg + "'";
        } else {
            files.push_back(arg);
        }
    }
    if (files.size() != 1) {
        return "expected one schedule file";
    }
    options.schedule_path = files[0];
    return {};
}

// One line on stderr, naming the command; returns `code`.
int fail(std::ostream& err, int code, const std::string& message) {
    err << "cuecut show: " << message << '\n';
    return code;
}

}  // namespace

int run_show(const std::vector<std::string>& args, std::ostream& out, std::ostream& err) {
    Options options;
    const std::string usage_problem = parse_options(args, options);
    if (!usage_problem.empty()) {
        err << "cuecut show: " << usage_problem << '\n' << kUsage << '\n';
        return kShowExitBadInput;
    }

    std::string schedule_text;
    if (!read_file(options.schedule_path, schedule_text)) {
        return fail(err, kExitBadInput, "cannot read " + options.schedule_path);
    }

    // The instance is optional. Without it the schedule is printed as the file states it: scene
    // ids and times, with no location or actors.
    std::optional<engine::ProblemInstance> instance;
    if (!options.instance_path.empty()) {
        std::string instance_text;
        if (!read_file(options.instance_path, instance_text)) {
            return fail(err, kExitBadInput, "cannot read " + options.instance_path);
        }
        engine::Result<engine::ProblemInstance> loaded = engine::load_instance_json(instance_text);
        if (!loaded.ok()) {
            return fail(err, exit_code_for(loaded.status()),
                        options.instance_path + ": " + loaded.status().to_string());
        }
        instance.emplace(std::move(loaded).value());
    }

    const engine::ProblemInstance* problem = instance ? &*instance : nullptr;
    const engine::Result<ShowView> view = read_show_view(schedule_text, problem);
    if (!view.ok()) {
        return fail(err, exit_code_for(view.status()),
                    options.schedule_path + ": " + view.status().to_string());
    }
    out << render_show(view.value(), options.color);
    return kShowExitOk;
}

}  // namespace cuecut::cli
