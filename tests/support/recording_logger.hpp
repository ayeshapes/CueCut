#pragma once

#include <string>
#include <utility>
#include <vector>

#include "cuecut/engine/logger.hpp"

namespace cuecut::testing {

// Logger that records every message, for asserting on what the engine logs.
class RecordingLogger final : public engine::Logger {
public:
    explicit RecordingLogger(engine::LogLevel minimum = engine::LogLevel::Trace)
        : minimum_(minimum) {}

    [[nodiscard]] bool enabled(engine::LogLevel level) const noexcept override {
        return level >= minimum_;
    }
    void log(engine::LogLevel level, std::string_view message) noexcept override {
        if (enabled(level)) {
            records_.emplace_back(level, std::string{message});
        }
    }

    [[nodiscard]] const std::vector<std::pair<engine::LogLevel, std::string>>& records() const {
        return records_;
    }

private:
    engine::LogLevel minimum_;
    std::vector<std::pair<engine::LogLevel, std::string>> records_;
};

}  // namespace cuecut::testing
