# cuecut_tests: GoogleTest suites for the libraries. Naming: docs/specs/testing.md
include(GoogleTest)

add_executable(cuecut_tests
    engine/actor_test.cpp
    engine/crew_test.cpp
    engine/day_interval_test.cpp
    engine/equipment_test.cpp
    engine/id_map_test.cpp
    engine/ids_test.cpp
    engine/library_name_test.cpp
    engine/location_test.cpp
    engine/logger_test.cpp
    engine/minute_window_test.cpp
    engine/page_count_test.cpp
    engine/production_calendar_test.cpp
    engine/result_test.cpp
    engine/scene_end_test.cpp
    engine/scene_test.cpp
    engine/status_test.cpp
    logging/spdlog_logger_test.cpp
    importer/library_name_test.cpp
    support/fixtures.cpp
    support/fixtures_test.cpp)
target_include_directories(cuecut_tests PRIVATE support)
target_compile_definitions(cuecut_tests PRIVATE
    CUECUT_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(cuecut_tests
    PRIVATE cuecut_engine cuecut_importer cuecut_logging cuecut_warnings GTest::gtest_main)

# One ctest entry per GoogleTest case, discovered after the build.
gtest_discover_tests(cuecut_tests)

# Benchmarks: built, never run by ctest.
add_subdirectory(bench)

# Unit tests for the Python tools (not benchmarks).
if(Python3_Interpreter_FOUND)
    add_test(NAME BenchJsonToCsv.PythonUnitTests
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/test_bench_json_to_csv.py")
    set_tests_properties(BenchJsonToCsv.PythonUnitTests PROPERTIES
        ENVIRONMENT "PYTHONPATH=${PROJECT_SOURCE_DIR}/tools;PYTHONDONTWRITEBYTECODE=1")
endif()
