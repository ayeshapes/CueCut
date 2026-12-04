# cuecut_bench: Google Benchmark executable. Built with the project, but NOT
# registered with ctest: benchmarks never run in the default test run.
# Run it with: cmake --build --preset bench   (see docs/specs/benchmarks.md)
add_executable(cuecut_bench dynamic_bitset_bench.cpp delta_bench.cpp)
target_link_libraries(cuecut_bench
    PRIVATE cuecut_engine cuecut_warnings benchmark::benchmark benchmark::benchmark_main)

set(CUECUT_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/bench")

if(Python3_Interpreter_FOUND)
    # Runs the benchmarks, writes JSON, then converts it to CSV.
    add_custom_target(cuecut_bench_run
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CUECUT_BENCH_OUT_DIR}"
        COMMAND cuecut_bench
                --benchmark_out=${CUECUT_BENCH_OUT_DIR}/results.json
                --benchmark_out_format=json
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/bench_json_to_csv.py"
                "${CUECUT_BENCH_OUT_DIR}/results.json"
                -o "${CUECUT_BENCH_OUT_DIR}/results.csv"
        DEPENDS cuecut_bench
        COMMENT "Running benchmarks; results in ${CUECUT_BENCH_OUT_DIR}"
        USES_TERMINAL
        VERBATIM)
else()
    message(STATUS "Python 3 not found: target cuecut_bench_run (JSON to CSV) is unavailable")
endif()
