#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "cuecut/engine/logger.hpp"
#include "cuecut/engine/result.hpp"

namespace spdlog {
class logger;
}  // namespace spdlog

namespace cuecut::logging {

// engine::Logger implemented on top of an spdlog logger.
class SpdlogLogger final : public engine::Logger {
public:
    explicit SpdlogLogger(std::shared_ptr<spdlog::logger> logger);

    [[nodiscard]] bool enabled(engine::LogLevel level) const noexcept override;
    void log(engine::LogLevel level, std::string_view message) noexcept override;

private:
    std::shared_ptr<spdlog::logger> logger_;
};

struct LoggingConfig {
    engine::LogLevel level = engine::LogLevel::Info;
    std::string logger_name = "cuecut";
    std::string pattern = "[%Y-%m-%d %H:%M:%S.%e] [%l] %v";
    bool console = true;  // colored output on stderr (stdout stays free for results)
    std::optional<std::string> file_path;  // also append to this file
};

// Builds a logger from the config. Returns InvalidArgument when no sink is
// configured and IoError when a sink cannot be opened. spdlog exceptions are
// translated here; none escape.
engine::Result<std::unique_ptr<SpdlogLogger>> make_spdlog_logger(
    const LoggingConfig& config) noexcept;

}  // namespace cuecut::logging
