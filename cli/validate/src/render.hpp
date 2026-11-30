#pragma once

#include <string>
#include <vector>

#include "cuecut/validator/validator.hpp"

namespace cuecut::cli {

// "The schedule is valid." or "The schedule has N violation(s):" and one line per violation.
std::string render_text(const std::vector<validator::Violation>& violations);

// {"valid", "violation_count", "violations": [{"message", "scene", "tag"}]}, keys in that
// (alphabetical) order, two-space indent, one trailing newline.
std::string render_json(const std::vector<validator::Violation>& violations);

}  // namespace cuecut::cli
