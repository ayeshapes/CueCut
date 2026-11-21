#pragma once

#include <cstdint>

#include "cuecut/engine/logger.hpp"
#include "cuecut/engine/result.hpp"

namespace cuecut::engine {

// SAMPLE of the engine error pattern (docs/specs/errors.md): validate, return
// Result instead of throwing, log through the injected Logger, never throw.
// TODO(time-model ticket): replace with the real time types once they exist.
//
// Minute at which a scene ends: start_minute + duration_minutes.
// InvalidArgument if start_minute < 0, duration_minutes <= 0, or the sum overflows.
Result<std::int32_t> scene_end_minute(std::int32_t start_minute, std::int32_t duration_minutes,
                                      Logger& logger) noexcept;

}  // namespace cuecut::engine
