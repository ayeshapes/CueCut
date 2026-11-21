#include "cuecut/logging/spdlog_logger.hpp"

#include <gtest/gtest.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/ostream_sink.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "fixtures.hpp"

using cuecut::engine::LogLevel;
using cuecut::engine::StatusCode;
using cuecut::logging::LoggingConfig;
using cuecut::logging::make_spdlog_logger;
using cuecut::logging::SpdlogLogger;

namespace {

std::shared_ptr<spdlog::logger> capture_logger(std::ostringstream& out,
                                               spdlog::level::level_enum level) {
    auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(out);
    auto logger = std::make_shared<spdlog::logger>("test", sink);
    logger->set_pattern("%l|%v");
    logger->set_level(level);
    return logger;
}

}  // namespace

TEST(SpdlogLogger, WritesMessagesThroughTheEngineInterface) {
    std::ostringstream out;
    SpdlogLogger logger{capture_logger(out, spdlog::level::info)};
    logger.log(LogLevel::Warn, "hold conflict");
    EXPECT_NE(out.str().find("warning|hold conflict"), std::string::npos);
}

TEST(SpdlogLogger, DropsMessagesBelowTheConfiguredLevel) {
    std::ostringstream out;
    SpdlogLogger logger{capture_logger(out, spdlog::level::info)};
    EXPECT_FALSE(logger.enabled(LogLevel::Debug));
    EXPECT_TRUE(logger.enabled(LogLevel::Info));
    logger.log(LogLevel::Debug, "noise");
    EXPECT_TRUE(out.str().empty());
}

TEST(SpdlogLogger, MapsEveryEngineLevelToTheMatchingSpdlogLevel) {
    std::ostringstream out;
    SpdlogLogger logger{capture_logger(out, spdlog::level::trace)};
    logger.log(LogLevel::Trace, "a");
    logger.log(LogLevel::Debug, "b");
    logger.log(LogLevel::Info, "c");
    logger.log(LogLevel::Warn, "d");
    logger.log(LogLevel::Error, "e");
    const std::string text = out.str();
    for (const char* expected : {"trace|a", "debug|b", "info|c", "warning|d", "error|e"}) {
        EXPECT_NE(text.find(expected), std::string::npos) << expected;
    }
}

TEST(SpdlogLogger, ToleratesANullSpdlogLogger) {
    SpdlogLogger logger{nullptr};
    EXPECT_FALSE(logger.enabled(LogLevel::Error));
    logger.log(LogLevel::Error, "ignored");
    SUCCEED();
}

TEST(MakeSpdlogLogger, BuildsAConsoleLoggerFromTheDefaultConfig) {
    const auto result = make_spdlog_logger(LoggingConfig{});
    ASSERT_TRUE(result.ok()) << result.status().to_string();
    EXPECT_TRUE(result.value()->enabled(LogLevel::Info));
    EXPECT_FALSE(result.value()->enabled(LogLevel::Debug));
}

TEST(MakeSpdlogLogger, HonoursTheConfiguredLevel) {
    LoggingConfig config;
    config.level = LogLevel::Debug;
    const auto result = make_spdlog_logger(config);
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value()->enabled(LogLevel::Debug));
    EXPECT_FALSE(result.value()->enabled(LogLevel::Trace));
}

TEST(MakeSpdlogLogger, RejectsAConfigWithoutAnySink) {
    LoggingConfig config;
    config.console = false;
    const auto result = make_spdlog_logger(config);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(MakeSpdlogLogger, ReportsIoErrorWhenTheLogFileCannotBeOpened) {
    LoggingConfig config;
    config.console = false;
    // A path below a regular file can never be created.
    config.file_path = (cuecut::testing::fixture_path("sample.txt") / "cuecut.log").string();
    const auto result = make_spdlog_logger(config);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::IoError);
}

TEST(MakeSpdlogLogger, WritesToTheConfiguredLogFile) {
    const auto path = std::filesystem::temp_directory_path() / "cuecut_logging_test.log";
    std::filesystem::remove(path);
    {
        LoggingConfig config;
        config.console = false;
        config.pattern = "%l|%v";
        config.file_path = path.string();
        auto result = make_spdlog_logger(config);
        ASSERT_TRUE(result.ok()) << result.status().to_string();
        result.value()->log(LogLevel::Info, "to file");
    }
    std::ifstream in{path};
    const std::string content{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
    EXPECT_NE(content.find("info|to file"), std::string::npos);
    std::filesystem::remove(path);
}
