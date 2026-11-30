# fixtures

Static input files for tests. Locate them at runtime with
`cuecut::testing::fixture_path("name")` from `tests/support/fixtures.hpp`;
never hard-code paths or rely on the working directory.

## Sample production

`sample.json` is one small production in the instance JSON format
(`docs/specs/instance-json.md`): 7 days, 12 scenes (S01..S12), 4 actors (A01..A04), 3 locations
(L01..L03), one dependency (S07 after S03) and one locked scene (S05, shot on day 0 only). The mock
API serves the same data: `web/mock/data/sample-instance.json` is a byte-for-byte copy, and
`tools/check_sample_sync.py` (ctest `SampleFixtureSync.*`) fails when they differ. Edit
`sample.json`, then copy it over the mock's file.

`sample-schedule.json` is a valid schedule for it in the format `cuecut validate` and `cuecut show` read (every scene
placed once, no hard constraint broken; `cuecut validate sample.json sample-schedule.json` exits 0). The Docker smoke test in
`.github/workflows/ci.yml` runs exactly that, so keep it valid when `sample.json` changes.

Three broken siblings, each the sample with one change, tested in `tests/engine/sample_fixture_test.cpp`:

| File | Change | Rejected with |
|------|--------|---------------|
| `sample-cyclic-dependency.json` | S03 also depends on S07 | `Infeasible`, `cycle S03 -> S07 -> S03` |
| `sample-unknown-actor.json` | S08 lists actor `A99`, which does not exist | `NotFound`, `scenes[7].actor_ids[1]: 'A99'` |
| `sample-empty-domain.json` | S11 is permitted only on day 3, when its only actor A03 is unavailable | `Infeasible`, `scenes S11` |
