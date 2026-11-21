#include "cuecut/engine/logger.hpp"

namespace cuecut::engine {

namespace {

class NullLogger final : public Logger {
public:
    [[nodiscard]] bool enabled(LogLevel /*level*/) const noexcept override { return false; }
    void log(LogLevel /*level*/, std::string_view /*message*/) noexcept override {}
};

}  // namespace

Logger& null_logger() noexcept {
    static NullLogger instance;
    return instance;
}

}  // namespace cuecut::engine
