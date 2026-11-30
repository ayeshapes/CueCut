# Benchmarks

Benchmarks use Google Benchmark (pinned in `vcpkg.json`). The executable is
`cuecut_bench`, built from `tests/bench/`.

## Running

Benchmarks only give meaningful numbers in an optimised build, so use the
`release` preset. One command builds and runs everything:

```
cmake --preset release
cmake --build --preset bench
```

This builds `cuecut_bench`, runs it, and writes two files under
`build/release/bench/`:

| File | Content |
|------|---------|
| `results.json` | Google Benchmark's own JSON output (full detail, plus machine context) |
| `results.csv` | flat table: `name,iterations,time,cpu_time` |

In `results.csv`, `time` is real time and `cpu_time` is CPU time, both **per
iteration, in nanoseconds** (the script converts whatever unit the JSON uses).
Aggregate rows (`_mean`, `_median`, `_stddev`, ...) appear with the suffix in the
name when repetitions are used. Benchmarks that report an error are skipped
with a note on stderr.

To run by hand, or to pass Google Benchmark flags (filter, repetitions):

```
build/release/tests/bench/cuecut_bench --benchmark_filter=DynamicBitset \
    --benchmark_repetitions=5 --benchmark_out=out.json --benchmark_out_format=json
python3 tools/bench_json_to_csv.py out.json -o out.csv
```

`tools/bench_json_to_csv.py` needs only Python 3. Without Python, CMake skips the
`cuecut_bench_run` target; you can still run `cuecut_bench` directly.

## Benchmarks are not tests

- `cuecut_bench` is built with the project (so it cannot rot), but it is **not**
  registered with ctest. `ctest` never runs benchmarks, locally or in CI.
- Do not assert on timings. A benchmark that fails because a machine is slow is noise.
- The converter script has its own unit tests, which ctest does run
  (`BenchJsonToCsv.PythonUnitTests`).

## Writing a benchmark

- Name it `BM_<FunctionOrClassUnderTest>` with an optional `_<Scenario>` suffix:
  `BM_DynamicBitset_And`, `BM_ConflictCheck_LargeDay`.
- Keep inputs deterministic: fixed sizes and a fixed seed (ADR 0004). No clocks, files or network.
- Use `benchmark::DoNotOptimize` on results so the compiler cannot delete the work.
- Money and time in benchmark inputs are integer minor units and minutes, as everywhere else.
- Put a benchmark file in `tests/bench/` and add it to `tests/bench/CMakeLists.txt`.
- `dynamic_bitset_bench.cpp` is the reference example: `DynamicBitset` against `std::vector<bool>`
  at 366 and 10000 bits, with a fixed seed.

## Reading results

Compare runs on the same machine and build type. Use several repetitions and look
at the median, not a single run. Do not compare numbers from `debug` or from the
sanitizer preset. Shared CI runners are noisy, so CI does not run benchmarks.
