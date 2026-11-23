# cuecut_engine: pure scheduling library. May link nlohmann/json and nothing else
# (enforced by a guard in the top-level CMakeLists.txt).
add_library(cuecut_engine STATIC
    src/actor.cpp
    src/crew.cpp
    src/day_interval.cpp
    src/engine.cpp
    src/equipment.cpp
    src/id_table.cpp
    src/location.cpp
    src/logger.cpp
    src/minute_window.cpp
    src/page_count.cpp
    src/production_calendar.cpp
    src/scene.cpp
    src/scene_end.cpp
    src/status.cpp)
target_include_directories(cuecut_engine PUBLIC include)
target_link_libraries(cuecut_engine
    PUBLIC  nlohmann_json::nlohmann_json
    PRIVATE cuecut_warnings)

# Separate target: the spdlog adapter for the engine's Logger interface.
add_subdirectory(logging)
