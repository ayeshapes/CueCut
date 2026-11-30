# cuecut_validator: the independent validator (ticket M4-22, docs/specs/validator.md).
#
# It checks a schedule against an instance and a constraint set and shares no code with the
# search. That is kept true twice:
#   - the link list: this target may link cuecut_engine (the data model) and nothing else; the
#     top-level CMakeLists.txt fails the configure step otherwise;
#   - the sources: tools/check_validator_boundary.sh, run by ctest and CI, fails when any file
#     in this directory includes a header that is not on its allow list.
# The engine must never link this target, and neither may the search.
add_library(cuecut_validator STATIC src/explain.cpp src/validator.cpp)
target_include_directories(cuecut_validator PUBLIC include)
target_link_libraries(cuecut_validator
    PUBLIC  cuecut_engine
    PRIVATE cuecut_warnings)
