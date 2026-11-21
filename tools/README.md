# tools

Small developer scripts. Standard-library Python 3 only; no build step.

| Script | Purpose |
|--------|---------|
| `bench_json_to_csv.py` | Convert Google Benchmark JSON to `name,iterations,time,cpu_time` CSV (times in ns). See `docs/specs/benchmarks.md`. |
| `test_bench_json_to_csv.py` | Unit tests for the converter; run by ctest as `BenchJsonToCsv.PythonUnitTests`. |
