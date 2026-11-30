# CueCut mock API (M3-22)

A small Fastify + TypeScript server that serves exactly the six endpoints of
`docs/specs/api-v0-draft.yaml` from the sample data in `data/`. **It never
computes a schedule.** Every job response carries `"mock": true`, and every
response of any kind carries the header `X-CueCut-Mock: true` (the web app reads
it to show its "Mock data" badge on first load).

```
cd web/mock
npm install
npm run mock        # http://127.0.0.1:4010/api/v1
npm test            # vitest
npm run typecheck
```

Environment: `PORT` (4010), `HOST` (127.0.0.1), `NODE_ENV=production` turns
response validation off, `MOCK_SCHEDULE=violation` makes `GET /schedule`
(without `job_id`) serve `sample-schedule-with-violation.json`.

## Contract guard

Outside production every response is validated against the OpenAPI document.
A body that does not fit, or a status the spec does not declare for that
operation, is replaced by a `500 INTERNAL` error envelope naming the problem
and logged as an error. Start-up also validates the sample files and refuses to
run if one no longer fits. So the mock cannot drift from the contract: change
the spec or the data and the tests or the first request will say so.

## Scripted jobs

- `POST /jobs` returns `202`, status `queued`, `progress: null`.
- Each `GET /jobs/{id}` is one step. The "time limit" is 10 polls: polls 1 to 9
  are `running` (progress 100 to 900 permille), poll 10 is `succeeded`.
- `best_penalty_points` is `null` on poll 1, then 9 integers that never
  increase and end at the sample schedule's penalty total. They come from the
  seed through SplitMix64 (mock only; not the engine's generator), so the same
  seed always gives the same sequence and different seeds usually differ.
- `POST /jobs/{id}/cancel`: a queued job becomes `cancelled` at once; a running
  job gets `cancel_requested: true` and becomes `cancelled` on its next poll;
  a finished job is returned unchanged.
- `GET /schedule?job_id=` for a succeeded job returns the sample schedule
  labelled with that job's id and seed. Any other job id is `NOT_FOUND`.

`data/sample-instance.json` is a byte-for-byte copy of `tests/fixtures/sample.json`, the engine
fixture; edit the fixture, then `cp` it here (`tools/check_sample_sync.py` fails when they differ).
The other sample files are marked `TODO(M1-18)`: they become engine fixtures later.
No CORS headers are sent; proxy through the web dev server.
