# cuecut_cli: runs the engine standalone. Must not link cuecut_api.
#
# The commands live in their own libraries (cli/common, cli/validate, cli/show) so tests can
# call them in process; this target adds the dispatcher (src/cli.cpp, a library so it can be
# tested too) and the executable.
add_library(cuecut_cli_lib STATIC src/cli.cpp)
target_include_directories(cuecut_cli_lib PUBLIC include)
target_link_libraries(cuecut_cli_lib
    PUBLIC  cuecut_cli_common cuecut_cli_show cuecut_cli_validate
    PRIVATE cuecut_warnings)

add_executable(cuecut_cli src/main.cpp)
set_target_properties(cuecut_cli PROPERTIES OUTPUT_NAME cuecut)
target_link_libraries(cuecut_cli
    PRIVATE cuecut_cli_lib cuecut_engine cuecut_importer cuecut_logging cuecut_warnings)
