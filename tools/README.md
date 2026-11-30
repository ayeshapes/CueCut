# tools

Small developer scripts. Standard-library Python 3 only; no build step.

| Script | Purpose |
|--------|---------|
| `bench_json_to_csv.py` | Convert Google Benchmark JSON to `name,iterations,time,cpu_time` CSV (times in ns). See `docs/specs/benchmarks.md`. |
| `check_validator_boundary.sh` | Fail when a file under `engine/validator/` includes a header that is not on the closed allow list (entries from `validator_deny_list.txt` are named), names a search namespace, or has CMake that links a search target. Run by ctest as `ValidatorBoundary.NoSearchHeaderIsIncluded` and by the `validator boundary` CI job. See `docs/specs/validator.md`. |
| `validator_deny_list.txt` | The one file to edit when the search gets a new directory or target: entries the validator must never include, name or link. Read by `check_validator_boundary.sh`. |
| `test_check_validator_boundary.py` | Tests for that check, including adding a search header to a copy and expecting failure; run by ctest as `ValidatorBoundary.CheckerFailsWhenASearchHeaderIsAdded`. |
| `check_sample_sync.py` | Fail when `web/mock/data/sample-instance.json` is not a byte-for-byte copy of `tests/fixtures/sample.json`; run by ctest as `SampleFixtureSync.MockCopyMatchesTheFixture`. |
| `test_check_sample_sync.py` | Unit tests for that check; run by ctest as `SampleFixtureSync.PythonUnitTests`. |
| `test_bench_json_to_csv.py` | Unit tests for the converter; run by ctest as `BenchJsonToCsv.PythonUnitTests`. |
