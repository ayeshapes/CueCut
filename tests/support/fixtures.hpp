#pragma once

#include <filesystem>
#include <string_view>

namespace cuecut::testing {

// Directory holding test fixtures (tests/fixtures in the source tree).
std::filesystem::path fixtures_dir();

// Path of a fixture relative to fixtures_dir(). Does not check existence.
std::filesystem::path fixture_path(std::string_view relative_path);

}  // namespace cuecut::testing
