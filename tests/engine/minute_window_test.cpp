#include "cuecut/engine/minute_window.hpp"

#include <gtest/gtest.h>

#include <vector>

using cuecut::engine::check_minute_window;
using cuecut::engine::MinuteWindow;
using cuecut::engine::normalize_minute_windows;
using cuecut::engine::StatusCode;

namespace {

MinuteWindow window(int start, int end) { return MinuteWindow{start, end}; }

}  // namespace

TEST(MinuteWindow, ContainsItsFirstMinuteButNotItsEnd) {
    const MinuteWindow w = window(540, 600);
    EXPECT_FALSE(w.contains(539));
    EXPECT_TRUE(w.contains(540));
    EXPECT_TRUE(w.contains(599));
    EXPECT_FALSE(w.contains(600));
    EXPECT_EQ(w.length(), 60);
}

TEST(MinuteWindow, ContainsAnotherWindowOnlyWhenItLiesEntirelyInside) {
    const MinuteWindow outer = window(480, 1020);
    EXPECT_TRUE(outer.contains(window(480, 1020)));
    EXPECT_TRUE(outer.contains(window(600, 700)));
    EXPECT_FALSE(outer.contains(window(479, 700)));
    EXPECT_FALSE(outer.contains(window(600, 1021)));
}

TEST(MinuteWindow, IsValidFromMidnightToMidnight) {
    EXPECT_TRUE(window(0, 1440).valid());
    EXPECT_TRUE(window(1320, 1440).valid());
    EXPECT_TRUE(window(600, 600).valid());
    EXPECT_TRUE(window(600, 600).empty());
}

TEST(MinuteWindow, IsInvalidWhenReversedOrOutsideTheDay) {
    EXPECT_FALSE(window(1320, 120).valid());
    EXPECT_FALSE(window(-1, 60).valid());
    EXPECT_FALSE(window(0, 1441).valid());
}

TEST(CheckMinuteWindow, AcceptsAWindowInsideTheDay) {
    EXPECT_TRUE(check_minute_window(window(480, 1020), "working hours", false).ok());
}

TEST(CheckMinuteWindow, RejectsAWindowThatCrossesMidnightAndSaysSo) {
    const auto status = check_minute_window(window(1320, 120), "permit time window", true);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(status.message(),
              "permit time window: end time is before start time; a window cannot cross "
              "midnight (split it into one window per day)");
    EXPECT_EQ(status.context().value_or(""), "start=1320, end=120");
}

TEST(CheckMinuteWindow, RejectsTimesOutsideTheDay) {
    EXPECT_EQ(check_minute_window(window(-5, 60), "w", true).message(),
              "w: times must be between 0 and 1440 minutes");
    EXPECT_EQ(check_minute_window(window(60, 1500), "w", true).message(),
              "w: times must be between 0 and 1440 minutes");
}

TEST(CheckMinuteWindow, RejectsAnEmptyWindowOnlyWhenAskedTo) {
    EXPECT_TRUE(check_minute_window(window(600, 600), "w", true).ok());
    const auto status = check_minute_window(window(600, 600), "w", false);
    EXPECT_EQ(status.code(), StatusCode::InvalidArgument);
    EXPECT_EQ(status.message(), "w: end time equals start time; the window is empty");
}

TEST(NormalizeMinuteWindows, SortsAndMergesOverlappingAndTouchingWindows) {
    const auto result =
        normalize_minute_windows({window(720, 900), window(480, 600), window(600, 660),
                                  window(650, 700), window(800, 1000), window(1100, 1100)});
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value(), (std::vector<MinuteWindow>{window(480, 700), window(720, 1000)}));
}

TEST(NormalizeMinuteWindows, ReturnsNothingForNothing) {
    const auto result = normalize_minute_windows({});
    ASSERT_TRUE(result.ok());
    EXPECT_TRUE(result.value().empty());
}

TEST(NormalizeMinuteWindows, RejectsAWindowThatCrossesMidnight) {
    const auto result = normalize_minute_windows({window(480, 600), window(1380, 60)});
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.status().code(), StatusCode::InvalidArgument);
}
