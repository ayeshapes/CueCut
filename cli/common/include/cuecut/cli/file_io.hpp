#pragma once

#include <string>

namespace cuecut::cli {

// The whole file at `path` as bytes. False, with `content` untouched, when the path cannot be
// opened or is not a readable regular file (a directory opens on some systems and reads as
// empty, which must not be mistaken for an empty document).
[[nodiscard]] bool read_file(const std::string& path, std::string& content);

}  // namespace cuecut::cli
