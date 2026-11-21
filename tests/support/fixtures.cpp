#include "fixtures.hpp"

#ifndef CUECUT_FIXTURES_DIR
#error "CUECUT_FIXTURES_DIR must be defined by tests/CMakeLists.txt"
#endif

namespace cuecut::testing {

std::filesystem::path fixtures_dir() { return std::filesystem::path{CUECUT_FIXTURES_DIR}; }

std::filesystem::path fixture_path(std::string_view relative_path) {
    return fixtures_dir() / std::filesystem::path{relative_path};
}

}  // namespace cuecut::testing
