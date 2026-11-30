# cuecut_cli_show: the `cuecut show` command (ticket X-01, docs/specs/show.md).
#
# A library, so the command can be tested in process; the cuecut_cli executable calls
# cuecut::cli::run_show. It reads a schedule file (and optionally an instance file) and prints
# the schedule as text. Formatting only: no scheduling logic. It links the engine (instance
# loader and data model) and the validator (the day wording in `explain`), never the other way.
add_library(cuecut_cli_show STATIC
    src/show_command.cpp
    src/show_render.cpp
    src/show_view.cpp)
target_include_directories(cuecut_cli_show PUBLIC include PRIVATE src)
target_link_libraries(cuecut_cli_show
    PUBLIC  cuecut_cli_common cuecut_engine cuecut_validator
    PRIVATE cuecut_warnings)
