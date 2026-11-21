# cuecut_cli: runs the engine standalone. Must not link cuecut_api.
add_executable(cuecut_cli src/main.cpp)
target_link_libraries(cuecut_cli
    PRIVATE cuecut_engine cuecut_importer cuecut_logging cuecut_warnings)
