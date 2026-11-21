# cuecut_engine: pure scheduling library. May link nlohmann/json and nothing else.
add_library(cuecut_engine STATIC src/engine.cpp)
target_link_libraries(cuecut_engine
    PUBLIC  nlohmann_json::nlohmann_json
    PRIVATE cuecut_warnings)
