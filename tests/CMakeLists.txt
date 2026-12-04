# cuecut_tests: GoogleTest suites for the libraries. Naming: docs/specs/testing.md
include(GoogleTest)

add_executable(cuecut_tests
    cli/cli_test.cpp
    cli/show_command_test.cpp
    cli/validate_command_test.cpp
    engine/actor_hold_rules_test.cpp
    engine/actor_payment_rules_test.cpp
    engine/actor_test.cpp
    engine/civil_date_test.cpp
    engine/company_moves_test.cpp
    engine/constraint_test.cpp
    engine/cost_breakdown_test.cpp
    engine/cost_evaluator_test.cpp
    engine/crew_test.cpp
    engine/drop_and_pickup_test.cpp
    engine/delta_evaluator_test.cpp
    engine/dynamic_bitset_test.cpp
    engine/equipment_test.cpp
    engine/graph_test.cpp
    engine/graph_topological_test.cpp
    engine/hard_constraint_test.cpp
    engine/id_map_test.cpp
    engine/ids_test.cpp
    engine/instance_json_test.cpp
    engine/library_name_test.cpp
    engine/location_fees_test.cpp
    engine/location_test.cpp
    engine/lock_test.cpp
    engine/logger_test.cpp
    engine/money_test.cpp
    engine/overtime_test.cpp
    engine/page_count_test.cpp
    engine/payment_rule_test.cpp
    engine/preprocess_test.cpp
    engine/problem_instance_test.cpp
    engine/production_calendar_test.cpp
    engine/result_test.cpp
    engine/sample_fixture_test.cpp
    engine/scene_test.cpp
    engine/schedule_move_test.cpp
    engine/schedule_test.cpp
    engine/shortest_path_test.cpp
    engine/soft_constraint_test.cpp
    engine/travel_closure_test.cpp
    engine/status_test.cpp
    engine/time_model_test.cpp
    engine/time_ranges_test.cpp
    engine/travel_matrix_test.cpp
    logging/spdlog_logger_test.cpp
    importer/library_name_test.cpp
    support/fixtures.cpp
    support/fixtures_test.cpp
    validator/explain_test.cpp
    validator/validator_agreement_test.cpp
    validator/validator_fixture.cpp
    validator/validator_test.cpp
    validator/violation_injection_test.cpp)
target_include_directories(cuecut_tests PRIVATE support validator)
target_compile_definitions(cuecut_tests PRIVATE
    CUECUT_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_link_libraries(cuecut_tests
    PRIVATE cuecut_cli_lib cuecut_cli_show cuecut_cli_validate cuecut_engine cuecut_importer cuecut_logging
            cuecut_validator cuecut_warnings
            GTest::gtest_main)

# One ctest entry per GoogleTest case, discovered after the build.
gtest_discover_tests(cuecut_tests)

# The real `cuecut` executable: process exit codes, golden output, stable bytes.
if(Python3_Interpreter_FOUND)
    add_test(NAME CliProcess.ExitCodesGoldenFilesAndStableOutput
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cli/cuecut_process_test.py"
                $<TARGET_FILE:cuecut_cli> "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    set_tests_properties(CliProcess.ExitCodesGoldenFilesAndStableOutput
        PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
endif()

# Benchmarks: built, never run by ctest.
add_subdirectory(bench)

# Unit tests for the Python tools (not benchmarks).
if(Python3_Interpreter_FOUND)
    add_test(NAME BenchJsonToCsv.PythonUnitTests
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/test_bench_json_to_csv.py")
    set_tests_properties(BenchJsonToCsv.PythonUnitTests PROPERTIES
        ENVIRONMENT "PYTHONPATH=${PROJECT_SOURCE_DIR}/tools;PYTHONDONTWRITEBYTECODE=1")
endif()

# The mock's sample instance must be a byte-for-byte copy of tests/fixtures/sample.json.
if(Python3_Interpreter_FOUND)
    add_test(NAME SampleFixtureSync.PythonUnitTests
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/test_check_sample_sync.py")
    add_test(NAME SampleFixtureSync.MockCopyMatchesTheFixture
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/check_sample_sync.py")
    set_tests_properties(SampleFixtureSync.PythonUnitTests SampleFixtureSync.MockCopyMatchesTheFixture
        PROPERTIES ENVIRONMENT "PYTHONPATH=${PROJECT_SOURCE_DIR}/tools;PYTHONDONTWRITEBYTECODE=1")
endif()

# The validator must stay independent of the search: the checker runs on the real tree, and its
# own tests add a search header to a throw-away copy and expect the check to fail.
find_program(CUECUT_BASH bash)
if(Python3_Interpreter_FOUND AND CUECUT_BASH)
    add_test(NAME ValidatorBoundary.NoSearchHeaderIsIncluded
        COMMAND ${CUECUT_BASH} "${PROJECT_SOURCE_DIR}/tools/check_validator_boundary.sh"
                "${PROJECT_SOURCE_DIR}")
    add_test(NAME ValidatorBoundary.CheckerFailsWhenASearchHeaderIsAdded
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/test_check_validator_boundary.py")
    set_tests_properties(ValidatorBoundary.CheckerFailsWhenASearchHeaderIsAdded
        PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
endif()
