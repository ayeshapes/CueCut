import { act, renderHook } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { Job, Schedule } from '@/api';
import scheduleJson from '../../mock/data/sample-schedule.json';
import { JobStore, TIME_LIMIT_STEPS } from '../../mock/src/jobs';
import { chartGeometry } from './run-chart';
import { POLL_MS, useJob } from './use-job';

const GET = vi.fn();
const POST = vi.fn();
vi.mock('@/api/client', () => ({ api: { GET: (...a: unknown[]) => GET(...a), POST: (...a: unknown[]) => POST(...a) } }));

const schedule = scheduleJson as unknown as Schedule;
const START = { profileId: 'default', seed: '42', limitSeconds: 600 };

/** The mock server's own scripted job, one step per GET /jobs/{id}. */
function wireMockStore(store = new JobStore(schedule)) {
  const find = (id: string) => {
    const rec = store.get(id);
    if (!rec) throw new Error(`no job ${id}`);
    return rec;
  };
  GET.mockImplementation((_path: string, init: { params: { path: { id: string } } }) => {
    const rec = find(init.params.path.id);
    store.poll(rec);
    return Promise.resolve({ data: store.view(rec) });
  });
  POST.mockImplementation((path: string, init: { body?: { profile_id: string; seed: string }; params?: { path: { id: string } } }) => {
    if (path === '/jobs') return Promise.resolve({ data: store.view(store.create(init.body!.profile_id, init.body!.seed)) });
    const rec = find(init.params!.path.id);
    store.cancel(rec);
    return Promise.resolve({ data: store.view(rec) });
  });
}

const jobGets = () => GET.mock.calls.length;

async function advance(ms: number) {
  await act(async () => {
    await vi.advanceTimersByTimeAsync(ms);
  });
}

async function started(seed = '42') {
  const hook = renderHook(() => useJob());
  await act(async () => {
    await hook.result.current.start({ ...START, seed });
  });
  return hook;
}

beforeEach(() => {
  vi.useFakeTimers();
  GET.mockReset();
  POST.mockReset();
  wireMockStore();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('useJob', () => {
  it('starts idle, then goes queued, running, succeeded, polling once a second and then stopping', async () => {
    const { result } = await started();
    expect(POST).toHaveBeenCalledWith('/jobs', { body: { profile_id: 'default', seed: '42' } });
    expect(result.current.run?.job.status).toBe('queued');
    expect(result.current.active).toBe(true);
    expect(jobGets()).toBe(0);

    await advance(POLL_MS - 1);
    expect(jobGets()).toBe(0);
    await advance(1);
    expect(jobGets()).toBe(1);
    expect(result.current.run?.job.status).toBe('running');
    expect(result.current.run?.elapsedMs).toBe(POLL_MS);

    await advance(POLL_MS * (TIME_LIMIT_STEPS - 2));
    expect(result.current.run?.job.status).toBe('running');
    await advance(POLL_MS);
    expect(result.current.run?.job.status).toBe('succeeded');
    expect(result.current.run?.job.result?.total_scenes).toBe(schedule.total_scenes);
    expect(result.current.active).toBe(false);

    const calls = jobGets();
    expect(calls).toBe(TIME_LIMIT_STEPS);
    await advance(10 * POLL_MS);
    expect(jobGets()).toBe(calls);
  });

  it('cancel posts once, then the job reports cancelled and polling stops', async () => {
    const { result } = await started();
    await advance(3 * POLL_MS);
    expect(result.current.run?.job.status).toBe('running');

    await act(async () => {
      await result.current.cancel();
    });
    expect(POST).toHaveBeenCalledWith('/jobs/{id}/cancel', { params: { path: { id: result.current.run!.job.id } } });
    expect(result.current.run?.job.cancel_requested).toBe(true);
    expect(result.current.run?.job.status).toBe('running'); // the engine has not stopped yet

    await advance(POLL_MS);
    expect(result.current.run?.job.status).toBe('cancelled');
    expect(result.current.active).toBe(false);

    const calls = jobGets();
    await advance(10 * POLL_MS);
    expect(jobGets()).toBe(calls);
    expect(POST.mock.calls.filter((c) => c[0] === '/jobs/{id}/cancel')).toHaveLength(1);
    expect(result.current.cancelError).toBeNull();
  });

  it('keeps the error envelope of a failed job and stops polling', async () => {
    const failed: Job = {
      id: 'job-0001',
      status: 'failed',
      profile_id: 'default',
      seed: '42',
      cancel_requested: false,
      progress: null,
      error: { code: 'INFEASIBLE', code_value: 5, message: 'no valid schedule exists' },
      result: null,
    };
    POST.mockResolvedValue({ data: { ...failed, status: 'queued', error: null } });
    GET.mockResolvedValue({ data: failed });
    const { result } = await started();
    await advance(POLL_MS);
    expect(result.current.run?.job.status).toBe('failed');
    expect(result.current.run?.job.error).toEqual({ code: 'INFEASIBLE', code_value: 5, message: 'no valid schedule exists' });
    expect(result.current.active).toBe(false);
    await advance(10 * POLL_MS);
    expect(jobGets()).toBe(1);
  });

  it('does not poll after unmount, and aborts the request that is in flight', async () => {
    const { result, unmount } = await started();
    await advance(2 * POLL_MS);
    expect(result.current.run?.job.status).toBe('running');
    const calls = jobGets();
    const lastSignal = (GET.mock.calls.at(-1)![1] as { signal: AbortSignal }).signal;
    expect(lastSignal.aborted).toBe(false);

    unmount();
    expect(lastSignal.aborted).toBe(true);
    await advance(10 * POLL_MS);
    expect(jobGets()).toBe(calls);
  });

  it('does not poll when unmounted before the first tick', async () => {
    const { unmount } = await started();
    unmount();
    await advance(10 * POLL_MS);
    expect(jobGets()).toBe(0);
  });

  it('asks for a cancel once when the time limit passes', async () => {
    const hook = renderHook(() => useJob());
    await act(async () => {
      await hook.result.current.start({ ...START, limitSeconds: 3 });
    });
    await advance(2 * POLL_MS);
    expect(POST.mock.calls.filter((c) => c[0] === '/jobs/{id}/cancel')).toHaveLength(0);
    await advance(POLL_MS);
    expect(POST.mock.calls.filter((c) => c[0] === '/jobs/{id}/cancel')).toHaveLength(1);
    expect(hook.result.current.run?.stoppedAtLimit).toBe(true);
    await advance(POLL_MS);
    expect(hook.result.current.run?.job.status).toBe('cancelled');
    expect(POST.mock.calls.filter((c) => c[0] === '/jobs/{id}/cancel')).toHaveLength(1);
  });
});

describe('chart points for a mock run', () => {
  it.each(['0', '1', '42', '12345678901234567890', '18446744073709551615'])('are non-increasing, and never slope up on the chart (seed %s)', async (seed) => {
    const { result } = await started(seed);
    await advance(POLL_MS * TIME_LIMIT_STEPS);
    expect(result.current.run?.job.status).toBe('succeeded');

    const { points } = result.current;
    expect(points.length).toBeGreaterThan(1);
    for (let i = 1; i < points.length; i++) {
      expect(points[i]!.value).toBeLessThanOrEqual(points[i - 1]!.value);
      expect(points[i]!.ms).toBeGreaterThan(points[i - 1]!.ms);
    }
    // The last cost is the sample schedule's, which is what Results shows.
    expect(points.at(-1)!.value).toBe(schedule.cost?.penalties.total_points);

    // Lower cost is lower on the page (larger y), so y never goes up the page as time passes.
    const g = chartGeometry(points, { width: 600, height: 220, left: 56, right: 16, top: 16, bottom: 40 });
    for (let i = 1; i < g.dots.length; i++) expect(g.dots[i]!.y).toBeGreaterThanOrEqual(g.dots[i - 1]!.y);
  });

  it('has no point before the first valid schedule exists', async () => {
    const { result } = await started();
    await advance(POLL_MS); // poll 1: running, no cost yet
    expect(result.current.run?.job.progress?.best_penalty_points).toBeNull();
    expect(result.current.points).toEqual([]);
    await advance(POLL_MS); // poll 2: first cost
    expect(result.current.points).toHaveLength(1);
  });
});
