# cuecut_tests: GoogleTest suites for the libraries.
add_executable(cuecut_tests src/placeholder_test.cpp)
target_link_libraries(cuecut_tests
    PRIVATE cuecut_engine cuecut_importer cuecut_warnings GTest::gtest_main)
add_test(NAME cuecut_tests COMMAND cuecut_tests)
