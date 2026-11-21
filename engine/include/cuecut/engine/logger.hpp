#pragma once

#include <cstdint>
#include <string_view>

namespace cuecut::engine {

enum class LogLevel : std::uint8_t { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4 };

// Abstract logging interface. The engine only ever calls this; the API and CLI
// supply an implementation (see cuecut_logging for the spdlog one). The engine
// takes a Logger& parameter: there is no global logger.
class Logger {
public:
    Logger() = default;
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;
    Logger(Logger&&) = delete;
    Logger& operator=(Logger&&) = delete;
    virtual ~Logger() = default;

    // Cheap check so callers can skip building a message that would be dropped.
    [[nodiscard]] virtual bool enabled(LogLevel level) const noexcept = 0;

    // Must not throw.
    virtual void log(LogLevel level, std::string_view message) noexcept = 0;
};

// A logger that discards everything. Useful default for tests and callers that do not log.
Logger& null_logger() noexcept;

}  // namespace cuecut::engine
