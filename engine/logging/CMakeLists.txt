# cuecut_logging: spdlog adapter for cuecut::engine::Logger. Depends on the engine;
# the engine must never depend on it.
add_library(cuecut_logging STATIC src/spdlog_logger.cpp)
target_include_directories(cuecut_logging PUBLIC include)
target_link_libraries(cuecut_logging
    PUBLIC  cuecut_engine spdlog::spdlog
    PRIVATE cuecut_warnings)
