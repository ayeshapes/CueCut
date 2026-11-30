#include "cuecut/cli/file_io.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace cuecut::cli {

bool read_file(const std::string& path, std::string& content) {
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (file.bad()) {
        return false;
    }
    content = std::move(text);
    return true;
}

}  // namespace cuecut::cli
