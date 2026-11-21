# cuecut_api: REST layer. Depends on the engine and importer, never the reverse.
add_executable(cuecut_api src/main.cpp)
target_link_libraries(cuecut_api
    PRIVATE cuecut_engine cuecut_importer cuecut_logging cuecut_warnings)
