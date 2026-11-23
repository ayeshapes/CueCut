#include "cuecut/engine/minute_window.hpp"

#include <string>
#include <utility>

#include "cuecut/engine/range_merge.hpp"

namespace cuecut::engine {

Status check_minute_window(const MinuteWindow& window, const std::string& what,
                           bool allow_empty) noexcept {
    const std::string detail =
        "start=" + std::to_string(window.start) + ", end=" + std::to_string(window.end);
    const auto in_day = [](std::int32_t minute) { return 0 <= minute && minute <= kMinutesPerDay; };

    if (!in_day(window.start) || !in_day(window.end)) {
        return Status::error(StatusCode::InvalidArgument,
                             what + ": times must be between 0 and 1440 minutes", detail);
    }
    if (window.end < window.start) {
        return Status::error(StatusCode::InvalidArgument,
                             what +
                                 ": end time is before start time; a window cannot cross midnight "
                                 "(split it into one window per day)",
                             detail);
    }
    if (!allow_empty && window.empty()) {
        return Status::error(StatusCode::InvalidArgument,
                             what + ": end time equals start time; the window is empty", detail);
    }
    return Status{};
}

Result<std::vector<MinuteWindow>> normalize_minute_windows(
    const std::vector<MinuteWindow>& windows) noexcept {
    for (const MinuteWindow& window : windows) {
        Status status = check_minute_window(window, "time window", /*allow_empty=*/true);
        if (!status.ok()) {
            return status;
        }
    }
    return detail::sort_and_merge(windows);
}

}  // namespace cuecut::engine
