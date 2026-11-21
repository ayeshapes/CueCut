#include "cuecut/engine/scene_end.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

#include "recording_logger.hpp"

using cuecut::engine::LogLevel;
using cuecut::engine::null_logger;
using cuecut::engine::scene_end_minute;
using cuecut::engine::StatusCode;
using cuecut::testing::RecordingLogger;

TEST(SceneEndMinute, AddsDurationToStart) {
    const auto result = scene_end_minute(480, 90, null_logger());
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), 570);
}

TEST(SceneEndMinute, AcceptsStartAtZero) {
    const auto result = scene_end_minute(0, 1, null_logger());
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), 1);
}

TEST(SceneEndMinute, RejectsNegativeStart) {
    const auto result = scene_end_minute(-1, 30, null_logger());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_EQ(result.status().context().value_or(""), "start_minute=-1");
}

TEST(SceneEndMinute, RejectsZeroDuration) {
    const auto result = scene_end_minute(480, 0, null_logger());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}

TEST(SceneEndMinute, RejectsOverflowInsteadOfWrapping) {
    constexpr std::int32_t kMax = std::numeric_limits<std::int32_t>::max();
    const auto result = scene_end_minute(kMax, 1, null_logger());
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
    EXPECT_TRUE(scene_end_minute(kMax - 1, 1, null_logger()).ok());
}

TEST(SceneEndMinute, LogsTheRejectionAtDebugLevel) {
    RecordingLogger logger;
    const auto result = scene_end_minute(-5, 30, logger);
    ASSERT_FALSE(result.ok());
    ASSERT_EQ(logger.records().size(), 1U);
    EXPECT_EQ(logger.records().front().first, LogLevel::Debug);
    EXPECT_EQ(logger.records().front().second, result.status().to_string());
}

TEST(SceneEndMinute, DoesNotLogOnSuccess) {
    RecordingLogger logger;
    ASSERT_TRUE(scene_end_minute(0, 10, logger).ok());
    EXPECT_TRUE(logger.records().empty());
}

TEST(SceneEndMinute, SkipsLoggingWhenDebugIsDisabled) {
    RecordingLogger logger{LogLevel::Info};
    ASSERT_FALSE(scene_end_minute(-5, 30, logger).ok());
    EXPECT_TRUE(logger.records().empty());
}
