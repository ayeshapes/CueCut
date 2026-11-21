#pragma once

#include <string_view>

namespace cuecut::engine {

// Linkage probe (TODO M0-04: remove once real engine API exists).
std::string_view library_name() noexcept;

}  // namespace cuecut::engine
