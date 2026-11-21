#include "cuecut/engine/scene_end.hpp"

#include <limits>
#include <string>

namespace cuecut::engine {

namespace {

Status check_scene_times(std::int32_t start_minute, std::int32_t duration_minutes) {
    if (start_minute < 0) {
        return Status::error(StatusCode::InvalidArgument, "start_minute must not be negative",
                             "start_minute=" + std::to_string(start_minute));
    }
    if (duration_minutes <= 0) {
        return Status::error(StatusCode::InvalidArgument, "duration_minutes must be positive",
                             "duration_minutes=" + std::to_string(duration_minutes));
    }
    if (duration_minutes > std::numeric_limits<std::int32_t>::max() - start_minute) {
        return Status::error(StatusCode::InvalidArgument, "scene end minute overflows",
                             "start_minute=" + std::to_string(start_minute) +
                                 ", duration_minutes=" + std::to_string(duration_minutes));
    }
    return Status{};
}

}  // namespace

Result<std::int32_t> scene_end_minute(std::int32_t start_minute, std::int32_t duration_minutes,
                                      Logger& logger) noexcept {
    const Status check = check_scene_times(start_minute, duration_minutes);
    if (!check.ok()) {
        if (logger.enabled(LogLevel::Debug)) {
            logger.log(LogLevel::Debug, check.to_string());
        }
        return check;
    }
    return start_minute + duration_minutes;
}

}  // namespace cuecut::engine
