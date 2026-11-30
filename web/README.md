# CueCut web (M7)

Next.js (App Router) + React + TypeScript (strict) + Tailwind v4. Node >= 22.
Dependencies are pinned to exact versions, like the rest of the repo.

## Commands

Run from `web/` unless noted. Install once with `npm install` (in `web/`, and in `web/mock/` for the mock).

| Command | What it does |
|---------|--------------|
| `cd mock && npm run mock` | Start the mock API on http://127.0.0.1:4010/api/v1 (sample data, never computes a schedule). |
| `npm run dev` | Dev server on http://localhost:3000. Start the mock first. |
| `npm run build` | Production build (also typechecks). |
| `npm start` | Serve the production build on :3000. Run `build` first. |
| `npm run typecheck` | `tsc --noEmit`, strict. |
| `npm run lint` | ESLint (Next rules, plus the money rules below). |
| `npm test` | Vitest, once. Use `npx vitest` for watch mode. |
| `cd mock && npm test` / `npm run typecheck` | The mock's own tests and typecheck. |

First run: `cd web/mock && npm install && npm run mock`, then in another terminal
`cd web && npm install && npm run dev`, and open http://localhost:3000.

## Run everything

Two commands, from the repo root. The first is once per machine; the second starts the mock API
and the app, drives a real browser through Run and Results, and stops both.

```sh
(cd web/mock && npm ci) && (cd web && npm ci && npx playwright install chromium)
cd web && npm run e2e
```

`npm run e2e` builds the app, so the first run takes a minute. It uses ports 4010 (mock) and
3100 (app) and fails if either is already in use. `npm test` still runs only the unit tests.

## Configuration

| Variable | Default | Meaning |
|----------|---------|---------|
| `NEXT_PUBLIC_API_BASE` | `http://localhost:4010` | Origin of the API, **no path**. The client appends `/api/v1`. |
| `NEXT_PUBLIC_PROJECT_NAME` | `Untitled project` | Shown in the top bar. The API v0 has no project name. |

See `.env.example`. Both are read at build time (`NEXT_PUBLIC_`), so restart `dev` or rebuild after changing them.

## Pages

- `/` redirects to `/production`.
- **Production** loads `GET /instance` and lists its scenes in a table
  (`components/production-view.tsx`, `components/scene-table.tsx`). Locations and
  actors show by name, falling back to the id when the API gives none; script
  length shows as pages and eighths (10 eighths is "1 2/8"). A failed load shows
  the API's error code and message, or "Could not reach the API".
- **Run** (`components/run-view.tsx`, `lib/use-job.ts`) starts a job from a profile and a seed, polls
  `GET /jobs/{id}` once a second, and draws best cost over time. Cancel is `POST /jobs/{id}/cancel`.
  The time limit is enforced by the page (it asks for a cancel), because the API has no such field.
  A succeeded job links to `/results?job_id=<id>`; failed and cancelled jobs show the API's error
  message. Polling stops when the job is final and when the page is left.
- **Results** loads `GET /instance` and `GET /schedule` (the committed schedule, or the schedule of
  `?job_id=`) and shows the stripboard, day and calendar views and the cost.

## Money

`formatMoney(amountMinor, currency)` in `src/lib/money.ts` is the only place money becomes text.

```ts
import { formatMoney } from '@/lib/money';
formatMoney(100, 'USD');   // "$1.00"
formatMoney(-5, 'USD');    // "-$0.05"
formatMoney(100, 'JPY');   // "¥100"
```

- Input is what the API sends: an integer in minor units and an ISO 4217 code. A
  non-integer or unsafe number throws `RangeError`; so does a malformed currency code.
- Integer arithmetic only: the digits are cut from the decimal string of the
  integer, so there is no division and nothing is rounded. ESLint fails the build
  on `/`, `toFixed`, `Number()`, `parseFloat` or `Math.*` in this file.
- `Intl` supplies only the currency's exponent (USD 2, JPY 0, KWD 3) and where the
  symbol and sign go. Output is en-US.
- Never format money any other way, and never turn an amount into a float, even to display it.

## API client

`src/api/client.ts`: [openapi-fetch](https://openapi-ts.dev/openapi-fetch/) over the generated `src/api/schema.d.ts`.
Paths, params, bodies and responses are all type-checked against the spec.

```ts
import { api } from '@/api/client';
const { data, error } = await api.GET('/instance');
```

**Browser requests go to `/api/v1` on the app's own origin**, and `next.config.ts`
rewrites them to `NEXT_PUBLIC_API_BASE`. The mock sends no CORS headers, so a
browser could not call it directly. Server-side code calls `NEXT_PUBLIC_API_BASE` directly.
`src/api/config.ts` holds this logic.

## "Mock data" badge

Shown in the top bar once any API response says it comes from the mock server
(`src/api/mock-flag.ts`, set by middleware in the client). Two signals count:

1. The `X-CueCut-Mock: true` header, sent by the mock on every response. This is
   what makes the badge appear on first load; the top bar makes one `GET /profiles` for it.
2. `Job.mock: true` in a job body (the spec's own signal).

The real API sends neither, so the badge never shows against it. Once seen it stays until reload.

## Layout

`src/app/layout.tsx`: left navigation (`SideNav`: Production, Run, Results) and
`TopBar` (project name, `MockBadge`). On narrow screens the navigation becomes a
row above the top bar.
