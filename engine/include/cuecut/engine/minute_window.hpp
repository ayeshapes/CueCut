#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// Minutes in a day. Every day is exactly 1440 minutes (ADR 0002).
inline constexpr std::int32_t kMinutesPerDay = 1440;

// TODO(M1-02): minimal stand-in for the time model's time-of-day interval, with
// only what the Location (M1-05) and ProductionCalendar (M1-07) models need.
//
// A span of minutes within ONE day, half-open: [start, end). 09:00 to 17:30 is
// {540, 1050}. `end` may be 1440 (midnight at the end of the day), so a window
// that runs to midnight is {start, 1440}.
//
// A window NEVER crosses midnight: end < start is invalid, not "wrapped".
// A night shift is two windows on two days. See docs/specs/domain-model.md.
struct MinuteWindow {
    std::int32_t start = 0;
    std::int32_t end = 0;

    // 0 <= start <= end <= 1440.
    [[nodiscard]] constexpr bool valid() const noexcept {
        return 0 <= start && start <= end && end <= kMinutesPerDay;
    }
    [[nodiscard]] constexpr bool empty() const noexcept { return start == end; }
    [[nodiscard]] constexpr std::int32_t length() const noexcept { return end - start; }
    // True when `minute` is in [start, end).
    [[nodiscard]] constexpr bool contains(std::int32_t minute) const noexcept {
        return start <= minute && minute < end;
    }
    // True when `other` lies entirely inside this window.
    [[nodiscard]] constexpr bool contains(const MinuteWindow& other) const noexcept {
        return start <= other.start && other.end <= end;
    }

    friend constexpr bool operator==(const MinuteWindow&, const MinuteWindow&) noexcept = default;
};

// Checks one window and explains the problem. `what` names the window for the
// message, e.g. "permit time window" or "Monday working hours"; the message
// starts with it. InvalidArgument when:
//   - a time is outside 0..1440,
//   - end is before start (a window cannot cross midnight), or
//   - the window is empty and `allow_empty` is false.
[[nodiscard]] Status check_minute_window(const MinuteWindow& window, const std::string& what,
                                         bool allow_empty) noexcept;

// Canonical form of a set of windows within one day: empty windows dropped,
// sorted by start, overlapping or touching windows merged. InvalidArgument if
// any window fails check_minute_window (empty windows are allowed here).
[[nodiscard]] Result<std::vector<MinuteWindow>> normalize_minute_windows(
    const std::vector<MinuteWindow>& windows) noexcept;

}  // namespace cuecut::engine
