#include "cuecut/engine/logger.hpp"

#include <gtest/gtest.h>

using cuecut::engine::LogLevel;
using cuecut::engine::null_logger;

TEST(NullLogger, IsDisabledAtEveryLevel) {
    for (const auto level :
         {LogLevel::Trace, LogLevel::Debug, LogLevel::Info, LogLevel::Warn, LogLevel::Error}) {
        EXPECT_FALSE(null_logger().enabled(level));
    }
}

TEST(NullLogger, AcceptsMessagesWithoutEffect) {
    null_logger().log(LogLevel::Error, "dropped");
    SUCCEED();
}

TEST(NullLogger, IsASingleInstance) { EXPECT_EQ(&null_logger(), &null_logger()); }
