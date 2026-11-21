#include "cuecut/logging/spdlog_logger.hpp"

#include <spdlog/logger.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <exception>
#include <vector>

namespace cuecut::logging {

namespace {

spdlog::level::level_enum to_spdlog_level(engine::LogLevel level) noexcept {
    switch (level) {
        case engine::LogLevel::Trace:
            return spdlog::level::trace;
        case engine::LogLevel::Debug:
            return spdlog::level::debug;
        case engine::LogLevel::Info:
            return spdlog::level::info;
        case engine::LogLevel::Warn:
            return spdlog::level::warn;
        case engine::LogLevel::Error:
            return spdlog::level::err;
    }
    return spdlog::level::off;
}

std::vector<spdlog::sink_ptr> make_sinks(const LoggingConfig& config) {
    std::vector<spdlog::sink_ptr> sinks;
    if (config.console) {
        sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
    }
    if (config.file_path.has_value()) {
        sinks.push_back(
            std::make_shared<spdlog::sinks::basic_file_sink_mt>(*config.file_path, false));
    }
    return sinks;
}

}  // namespace

SpdlogLogger::SpdlogLogger(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

bool SpdlogLogger::enabled(engine::LogLevel level) const noexcept {
    return logger_ != nullptr && logger_->should_log(to_spdlog_level(level));
}

void SpdlogLogger::log(engine::LogLevel level, std::string_view message) noexcept {
    if (logger_ != nullptr) {
        logger_->log(to_spdlog_level(level), spdlog::string_view_t{message.data(), message.size()});
    }
}

engine::Result<std::unique_ptr<SpdlogLogger>> make_spdlog_logger(
    const LoggingConfig& config) noexcept {
    if (!config.console && !config.file_path.has_value()) {
        return engine::Status::error(engine::StatusCode::InvalidArgument,
                                     "logging config has no sink", "console=false, no file_path");
    }
    try {
        auto sinks = make_sinks(config);
        auto inner =
            std::make_shared<spdlog::logger>(config.logger_name, sinks.begin(), sinks.end());
        inner->set_pattern(config.pattern);
        inner->set_level(to_spdlog_level(config.level));
        inner->flush_on(spdlog::level::warn);
        return std::make_unique<SpdlogLogger>(std::move(inner));
    } catch (const std::exception& e) {
        return engine::Status::error(engine::StatusCode::IoError, "cannot create logger", e.what());
    } catch (...) {
        return engine::Status::error(engine::StatusCode::Internal,
                                     "unknown failure creating logger");
    }
}

}  // namespace cuecut::logging
