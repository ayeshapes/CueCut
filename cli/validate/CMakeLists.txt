# cuecut_cli_validate: the `cuecut validate` command (ticket M5-12, docs/specs/validator.md).
#
# A library, so the command can be tested in process; the cuecut_cli executable calls
# cuecut::cli::run_validate. It reads two files, hands them to the engine's loader and the
# independent validator, and prints what they return. It contains no scheduling logic and links
# only the engine and the validator, never the other way round.
add_library(cuecut_cli_validate STATIC
    src/render.cpp
    src/schedule_reader.cpp
    src/standard_constraints.cpp
    src/validate_command.cpp)
target_include_directories(cuecut_cli_validate PUBLIC include PRIVATE src)
target_link_libraries(cuecut_cli_validate
    PUBLIC  cuecut_cli_common cuecut_engine cuecut_validator
    PRIVATE cuecut_warnings)
