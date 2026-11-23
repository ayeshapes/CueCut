#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// Script page counts are stored as integer eighths of a page: 11 means 1 3/8
// pages. These functions convert to and from the usual script-breakdown text.
//
// Text forms: "2" (whole pages), "3/8" (eighths only), "1 3/8" (both). A
// fraction is always written in eighths and never reduced ("4/8", not "1/2").

// Eighths must be >= 0 (InvalidArgument otherwise).
//   0 -> "0", 3 -> "3/8", 8 -> "1", 11 -> "1 3/8", 16 -> "2"
[[nodiscard]] Result<std::string> format_page_eighths(std::int32_t eighths) noexcept;

// Exact inverse of format_page_eighths: parse(format(n)) == n for every n >= 0.
// Accepts only the three forms above with a numerator from 1 to 7. Anything
// else, and any value that does not fit in 32 bits, is InvalidArgument.
[[nodiscard]] Result<std::int32_t> parse_page_eighths(std::string_view text) noexcept;

}  // namespace cuecut::engine
