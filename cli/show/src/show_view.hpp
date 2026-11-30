#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cuecut/engine/problem_instance.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::cli {

// What `cuecut show` prints, as plain data: the schedule file's content, with scene details
// filled in from the instance when there is one. Nothing here is computed; it is read.

struct ShowSlot {
    std::int32_t start = 0;  // minutes, as in the file
    std::int32_t end = 0;
    std::string scene;  // the scene's external id
    bool locked = false;
    bool has_detail = false;  // true when an instance was given: location and actors are known
    std::string location;     // external id
    std::vector<std::string> actors;  // external ids, in the scene's order
};

struct ShowDay {
    std::optional<std::string> date;  // verbatim from the file; never derived
    std::vector<ShowSlot> slots;      // running order, as in the file
};

struct ShowView {
    std::vector<ShowDay> days;  // day index = position
    // Present only when the file carries a validator result: the plain-language message of
    // each violation, in the file's order. An empty vector is a result with no violations.
    std::optional<std::vector<std::string>> violations;
};

// Reads a schedule file's text. `problem` may be null (no instance given). Format and errors:
// docs/specs/show.md. Anything wrong is InvalidArgument with a message naming what is wrong.
[[nodiscard]] engine::Result<ShowView> read_show_view(const std::string& text,
                                                      const engine::ProblemInstance* problem);

}  // namespace cuecut::cli
