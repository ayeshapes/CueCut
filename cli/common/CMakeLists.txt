# cuecut_cli_common: what every `cuecut` command shares: exit codes and file reading.
# No scheduling logic; links only the engine (for Status).
add_library(cuecut_cli_common STATIC src/file_io.cpp)
target_include_directories(cuecut_cli_common PUBLIC include)
target_link_libraries(cuecut_cli_common
    PUBLIC  cuecut_engine
    PRIVATE cuecut_warnings)
