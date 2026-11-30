#pragma once

#include <cstdint>
#include <string>

#include "show_view.hpp"

namespace cuecut::cli {

// "09:00" for 540 minutes. Hours are not wrapped at 24 ("25:30" for 1530), so a late call is read
// as it was written. Integer arithmetic only.
std::string format_time(std::int32_t minutes);

// The text `cuecut show` prints for `view`. A pure function of its arguments: the same view gives
// the same bytes. With `color` false there is no escape sequence anywhere in the result.
std::string render_show(const ShowView& view, bool color);

}  // namespace cuecut::cli
