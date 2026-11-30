import type { FastifyInstance } from 'fastify';
import { afterEach, beforeEach, describe, expect, it } from 'vitest';
import { loadData } from '../src/data';
import { bestPenaltySequence, TIME_LIMIT_STEPS } from '../src/jobs';
import { buildServer } from '../src/server';
import { API, contract, costsOf, createJob, expectValid, poll, runToEnd } from './helpers';

let app: FastifyInstance;
beforeEach(() => {
  app = buildServer();
});
afterEach(async () => {
  await app.close();
});

const sample = loadData();
const FINAL = sample.schedule.cost!.penalties.total_points;

describe('every endpoint returns a body valid against its schema', () => {
  it('GET /instance', async () => {
    const res = await app.inject({ method: 'GET', url: `${API}/instance` });
    expect(res.statusCode).toBe(200);
    expect(expectValid(res, 'GET', '/instance')).toEqual(sample.instance);
  });

  it('GET /schedule (committed, and for a finished job)', async () => {
    const committed = await app.inject({ method: 'GET', url: `${API}/schedule` });
    expect(committed.statusCode).toBe(200);
    expect(expectValid(committed, 'GET', '/schedule')).toEqual(sample.schedule);

    const { id } = await createJob(app, '7');
    await runToEnd(app, id);
    const res = await app.inject({ method: 'GET', url: `${API}/schedule?job_id=${id}` });
    expect(res.statusCode).toBe(200);
    const body = expectValid(res, 'GET', '/schedule');
    expect(body).toEqual({ ...sample.schedule, job_id: id, seed: '7', rng_version: 1 });
  });

  it('GET /profiles', async () => {
    const res = await app.inject({ method: 'GET', url: `${API}/profiles` });
    expect(res.statusCode).toBe(200);
    expect(expectValid(res, 'GET', '/profiles')).toEqual(sample.profiles);
  });

  it('POST /jobs, GET /jobs/{id}, POST /jobs/{id}/cancel', async () => {
    const created = await app.inject({ method: 'POST', url: `${API}/jobs`, payload: { profile_id: 'default', seed: '42' } });
    expect(created.statusCode).toBe(202);
    expect(created.headers['location']).toMatch(/^\/api\/v1\/jobs\/job-\d{4}$/);
    const job = expectValid(created, 'POST', '/jobs') as { id: string };

    const got = await app.inject({ method: 'GET', url: `${API}/jobs/${job.id}` });
    expectValid(got, 'GET', '/jobs/{id}');

    const cancelled = await app.inject({ method: 'POST', url: `${API}/jobs/${job.id}/cancel` });
    expect(cancelled.statusCode).toBe(200);
    expectValid(cancelled, 'POST', '/jobs/{id}/cancel');
  });

  it('every error response is the one envelope, with the declared status', async () => {
    const cases = [
      ['GET', '/schedule?job_id=bad%20id', 400, '/schedule'],
      ['GET', '/schedule?job_id=job-9999', 404, '/schedule'],
      ['GET', '/jobs/job-9999', 404, '/jobs/{id}'],
      ['POST', '/jobs/job-9999/cancel', 404, '/jobs/{id}/cancel'],
    ] as const;
    for (const [method, url, status, specPath] of cases) {
      const res = await app.inject({ method, url: API + url });
      expect(res.statusCode).toBe(status);
      expectValid(res, method, specPath);
    }
    for (const payload of [{ profile_id: 'default' }, { profile_id: 'default', seed: '-1' }, { profile_id: 'default', seed: '18446744073709551616' }]) {
      const res = await app.inject({ method: 'POST', url: `${API}/jobs`, payload });
      expect(res.statusCode).toBe(400);
      expect(expectValid(res, 'POST', '/jobs')).toMatchObject({ error: { code: 'INVALID_ARGUMENT', code_value: 1 } });
    }
    const noProfile = await app.inject({ method: 'POST', url: `${API}/jobs`, payload: { profile_id: 'nope', seed: '1' } });
    expect(noProfile.statusCode).toBe(404);
    expectValid(noProfile, 'POST', '/jobs');
    const badJson = await app.inject({ method: 'POST', url: `${API}/jobs`, headers: { 'content-type': 'application/json' }, payload: '{bad' });
    expect(badJson.statusCode).toBe(400);
    expectValid(badJson, 'POST', '/jobs');
  });

  it('nothing on the wire is a float', async () => {
    const { id } = await createJob(app, '42');
    const bodies = [
      (await app.inject({ method: 'GET', url: `${API}/instance` })).json(),
      (await app.inject({ method: 'GET', url: `${API}/schedule` })).json(),
      ...(await runToEnd(app, id)),
    ];
    const walk = (n: unknown): void => {
      if (typeof n === 'number') expect(Number.isInteger(n)).toBe(true);
      else if (Array.isArray(n)) n.forEach(walk);
      else if (n && typeof n === 'object') Object.values(n).forEach(walk);
    };
    bodies.forEach(walk);
  });
});

describe('scripted jobs', () => {
  it('advances on each poll: queued, 9 running polls, then succeeded with the sample result', async () => {
    const { id } = await createJob(app, '42');
    const views = await runToEnd(app, id);
    expect(views).toHaveLength(TIME_LIMIT_STEPS);
    expect(views.map((v) => v.status)).toEqual([...Array(TIME_LIMIT_STEPS - 1).fill('running'), 'succeeded']);
    const permille = views.map((v) => v.progress!.progress_permille);
    expect(permille).toEqual([...permille].sort((a, b) => a - b));
    expect(new Set(permille).size).toBe(permille.length); // strictly advancing
    expect(permille.at(-1)).toBe(1000);
    const last = await poll(app, id); // polling a finished job changes nothing
    expect(last).toEqual(views.at(-1));
  });

  it('same seed gives the same cost sequence; it is integer, non-increasing and ends at the sample cost', async () => {
    const a = costsOf(await runToEnd(app, (await createJob(app, '42')).id));
    const b = costsOf(await runToEnd(app, (await createJob(app, '42')).id));
    expect(a).toEqual(b);
    expect(a).toEqual(bestPenaltySequence(42n, FINAL));
    expect(a).toHaveLength(TIME_LIMIT_STEPS - 1);
    expect(a.every(Number.isInteger)).toBe(true);
    for (let i = 1; i < a.length; i++) expect(a[i]).toBeLessThanOrEqual(a[i - 1]!);
    expect(a.at(-1)).toBe(FINAL);
  });

  it('different seeds may differ, and every seed still gives a valid non-increasing sequence', async () => {
    const seen = new Set<string>();
    for (const seed of ['0', '1', '2', '3', '18446744073709551615']) {
      const costs = costsOf(await runToEnd(app, (await createJob(app, seed)).id));
      for (let i = 1; i < costs.length; i++) expect(costs[i]).toBeLessThanOrEqual(costs[i - 1]!);
      expect(costs.at(-1)).toBe(FINAL);
      seen.add(costs.join(','));
    }
    expect(seen.size).toBeGreaterThan(1);
  });

  it('every job response carries mock: true', async () => {
    const created = await createJob(app, '5');
    expect(created).toMatchObject({ mock: true });
    expect((await poll(app, created.id)).mock).toBe(true);
    const cancelled = await app.inject({ method: 'POST', url: `${API}/jobs/${created.id}/cancel` });
    expect(cancelled.json()).toMatchObject({ mock: true });
  });
});

describe('cancel', () => {
  it('moves a queued job straight to cancelled, and it stays there', async () => {
    const { id } = await createJob(app, '1');
    const res = await app.inject({ method: 'POST', url: `${API}/jobs/${id}/cancel` });
    expect(res.json()).toMatchObject({ status: 'cancelled', cancel_requested: true, progress: null });
    expect((await poll(app, id)).status).toBe('cancelled');
    const schedule = await app.inject({ method: 'GET', url: `${API}/schedule?job_id=${id}` });
    expect(schedule.statusCode).toBe(404); // a cancelled job produced no schedule
  });

  it('moves a running job to cancelled on its next poll', async () => {
    const { id } = await createJob(app, '1');
    await poll(app, id);
    await poll(app, id);
    const res = await app.inject({ method: 'POST', url: `${API}/jobs/${id}/cancel` });
    expect(res.json()).toMatchObject({ status: 'running', cancel_requested: true });
    const after = await poll(app, id);
    expect(after.status).toBe('cancelled');
    expect(await poll(app, id)).toEqual(after); // no further advance
  });

  it('is idempotent, and leaves a finished job unchanged', async () => {
    const { id } = await createJob(app, '1');
    const finished = (await runToEnd(app, id)).at(-1);
    const res = await app.inject({ method: 'POST', url: `${API}/jobs/${id}/cancel` });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ status: 'succeeded', cancel_requested: false });
    expect(await poll(app, id)).toEqual(finished);

    const other = await createJob(app, '2');
    await app.inject({ method: 'POST', url: `${API}/jobs/${other.id}/cancel` });
    const again = await app.inject({ method: 'POST', url: `${API}/jobs/${other.id}/cancel` });
    expect(again.json()).toMatchObject({ status: 'cancelled' });
  });
});

describe('unknown ids and routes use the error envelope', () => {
  it('unknown job id', async () => {
    for (const [method, url] of [['GET', '/jobs/job-0042'], ['POST', '/jobs/job-0042/cancel']] as const) {
      const res = await app.inject({ method, url: API + url });
      expect(res.statusCode).toBe(404);
      expect(res.json()).toEqual({
        error: { code: 'NOT_FOUND', code_value: 2, message: 'job does not exist', context: 'job job-0042' },
      });
    }
  });

  it('unknown route', async () => {
    const res = await app.inject({ method: 'GET', url: `${API}/nothing` });
    expect(res.statusCode).toBe(404);
    expect(contract.validateSchema('ErrorResponse', res.json())).toEqual([]);
  });
});

describe('the mock cannot drift from the contract', () => {
  it('a response that breaks the OpenAPI document becomes a 500 INTERNAL envelope', async () => {
    const bad = loadData();
    (bad.instance as { day_count: number }).day_count = 7.5; // a float, and not even a whole day
    const drifting = buildServer({ data: bad, selfCheck: false });
    const res = await drifting.inject({ method: 'GET', url: `${API}/instance` });
    expect(res.statusCode).toBe(500);
    const body = res.json();
    expect(body.error.code).toBe('INTERNAL');
    expect(body.error.message).toContain('violates the contract');
    await drifting.close();
  });

  it('start-up refuses sample data that does not fit the contract', () => {
    const bad = loadData();
    delete (bad.schedule as { hash?: string }).hash;
    expect(() => buildServer({ data: bad })).toThrow(/does not match the contract/);
  });

  it('the validator itself rejects floats, missing fields and unexpected fields', () => {
    expect(contract.validateSchema('Money', { amount_minor: 1.5, currency: 'USD' })).not.toEqual([]);
    expect(contract.validateSchema('Money', { amount_minor: 100 })).not.toEqual([]);
    expect(contract.validateSchema('Money', { amount_minor: 100, currency: 'USD', extra: 1 })).not.toEqual([]);
    expect(contract.validateSchema('Money', { amount_minor: 100, currency: 'USD' })).toEqual([]);
  });

  it('with validation off (production), a drifting body is passed through', async () => {
    const bad = loadData();
    (bad.instance as { day_count: number }).day_count = 7.5;
    const prod = buildServer({ data: bad, selfCheck: false, validateResponses: false });
    expect((await prod.inject({ method: 'GET', url: `${API}/instance` })).statusCode).toBe(200);
    await prod.close();
  });

  it('serves the violation sample on request, still valid against the contract', async () => {
    const v = buildServer({ scenario: 'violation' });
    const res = await v.inject({ method: 'GET', url: `${API}/schedule` });
    expect(res.statusCode).toBe(200);
    expect(res.json().violations).toHaveLength(1);
    await v.close();
  });
});

describe('the mock says so on every response', () => {
  it('sends X-CueCut-Mock on successes and on errors', async () => {
    for (const url of [`${API}/instance`, `${API}/profiles`, `${API}/jobs/job-9999`, `${API}/nope`]) {
      const res = await app.inject({ method: 'GET', url });
      expect(res.headers['x-cuecut-mock'], url).toBe('true');
    }
  });
});
