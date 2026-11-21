#pragma once

#include <string_view>

namespace cuecut::importer {

// Linkage probe (TODO M0-04: remove once real importer API exists).
std::string_view library_name();

}  // namespace cuecut::importer
