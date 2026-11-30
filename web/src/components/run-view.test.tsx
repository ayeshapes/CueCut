import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { Job } from '@/api';
import profilesJson from '../../mock/data/sample-profiles.json';
import { parseLimitSeconds, RunView } from './run-view';

const GET = vi.fn();
const POST = vi.fn();
vi.mock('@/api/client', () => ({ api: { GET: (...a: unknown[]) => GET(...a), POST: (...a: unknown[]) => POST(...a) } }));

const items = profilesJson.items;
const COSTS = [4000, 3800, 3500, 3300, 3100, 3000, 2900, 2800, 2700];

function job(poll: number, over: Partial<Job> = {}): Job {
  const base = { id: 'job-0001', profile_id: 'default', seed: '42', cancel_requested: false, mock: true as const, error: null, result: null };
  if (poll === 0) return { ...base, status: 'queued', progress: null, ...over };
  return {
    ...base,
    status: poll >= 10 ? 'succeeded' : 'running',
    progress: {
      phase: poll < 2 ? 'LOADING' : poll < 10 ? 'IMPROVING' : 'VALIDATING',
      progress_permille: poll * 100,
      iterations: poll * 250,
      best_penalty_points: poll >= 2 ? (COSTS[poll - 2] ?? null) : null,
    },
    ...over,
  };
}

/** Wire the mocked API. `poll(n)` is the reply to the nth GET /jobs/{id}. */
function wire(poll: (n: number) => unknown = (n) => ({ data: job(n) })) {
  let polls = 0;
  GET.mockImplementation((path: string) => {
    if (path === '/profiles') return Promise.resolve({ data: { items } });
    polls += 1;
    return Promise.resolve(poll(polls));
  });
  POST.mockImplementation((path: string) => {
    if (path === '/jobs') return Promise.resolve({ data: job(0) });
    return Promise.resolve({ data: job(polls, { cancel_requested: true }) });
  });
}

const jobGets = () => GET.mock.calls.filter((c) => c[0] === '/jobs/{id}').length;
const cancelPosts = () => POST.mock.calls.filter((c) => c[0] === '/jobs/{id}/cancel').length;

async function advance(ms: number) {
  await act(async () => {
    await vi.advanceTimersByTimeAsync(ms);
  });
}

async function mount(props: Parameters<typeof RunView>[0] = {}) {
  render(<RunView {...props} />);
  await advance(0); // let GET /profiles resolve
}

const seedBox = () => screen.getByLabelText('Seed');
const limitBox = () => screen.getByLabelText('Time limit (seconds)');
const startBtn = () => screen.getByRole('button', { name: 'Start' });

async function startRun(seed = '42') {
  fireEvent.change(seedBox(), { target: { value: seed } });
  await act(async () => {
    fireEvent.click(startBtn());
  });
}

beforeEach(() => {
  vi.useFakeTimers();
  GET.mockReset();
  POST.mockReset();
  wire();
});
afterEach(() => {
  vi.useRealTimers();
});

describe('setup form', () => {
  it('lists the profiles from GET /profiles and describes the selected one', async () => {
    await mount();
    expect(GET).toHaveBeenCalledWith('/profiles', expect.anything());
    const select = screen.getByLabelText('Profile');
    expect(Array.from((select as HTMLSelectElement).options).map((o) => o.text)).toEqual(items.map((p) => p.name));
    expect(screen.getByText(items[0]!.description!)).toBeInTheDocument();
    fireEvent.change(select, { target: { value: 'fewer-moves' } });
    expect(screen.getByText(items[1]!.description!)).toBeInTheDocument();
  });

  it('keeps Start disabled until the seed and the time limit are valid', async () => {
    await mount();
    expect(startBtn()).toBeDisabled(); // no seed yet
    for (const bad of ['-1', 'abc', '1.5', '007', '18446744073709551616']) {
      fireEvent.change(seedBox(), { target: { value: bad } });
      expect(startBtn()).toBeDisabled();
      expect(seedBox()).toHaveAttribute('aria-invalid', 'true');
    }
    fireEvent.change(seedBox(), { target: { value: '18446744073709551615' } });
    expect(startBtn()).toBeEnabled();
    for (const bad of ['0', '-5', '3601', '2.5', '']) {
      fireEvent.change(limitBox(), { target: { value: bad } });
      expect(startBtn()).toBeDisabled();
    }
    fireEvent.change(limitBox(), { target: { value: '3600' } });
    expect(startBtn()).toBeEnabled();
  });

  it('the Random button fills the seed field and shows the seed it chose', async () => {
    await mount({ makeSeed: () => '18446744073709551615' });
    fireEvent.click(screen.getByRole('button', { name: 'Random' }));
    expect(seedBox()).toHaveValue('18446744073709551615');
    expect(screen.getByRole('status')).toHaveTextContent('Random seed chosen: 18446744073709551615');
    expect(startBtn()).toBeEnabled();
    fireEvent.change(seedBox(), { target: { value: '5' } }); // typing over it clears the note
    expect(screen.queryByText(/Random seed chosen/)).toBeNull();
  });

  it('offers a retry when the profiles cannot be loaded', async () => {
    GET.mockImplementation((path: string) =>
      path === '/profiles' ? Promise.resolve({ error: { error: { code: 'INTERNAL', message: 'boom' } } }) : Promise.reject(new Error('unexpected')),
    );
    await mount();
    expect(screen.getByRole('alert')).toHaveTextContent('INTERNAL: boom');
    wire();
    await act(async () => {
      fireEvent.click(screen.getByRole('button', { name: 'Try again' }));
    });
    expect(screen.getByLabelText('Profile')).toBeInTheDocument();
  });

  it('parseLimitSeconds takes whole seconds from 1 to 3600', () => {
    expect(parseLimitSeconds('1')).toBe(1);
    expect(parseLimitSeconds(' 3600 ')).toBe(3600);
    for (const bad of ['0', '3601', '01', '1.5', 'x', '']) expect(parseLimitSeconds(bad)).toBeNull();
  });
});

describe('running a job', () => {
  it('creates the job with exactly the profile and seed, and nothing else', async () => {
    await mount();
    fireEvent.change(screen.getByLabelText('Profile'), { target: { value: 'fewer-moves' } });
    fireEvent.change(limitBox(), { target: { value: '90' } });
    await startRun('12345678901234567890');
    expect(POST).toHaveBeenCalledWith('/jobs', { body: { profile_id: 'fewer-moves', seed: '12345678901234567890' } });
    expect(screen.getByTestId('job-status')).toHaveTextContent('Queued');
  });

  it('polls GET /jobs/{id} once a second and shows status, elapsed, iterations and best cost', async () => {
    await mount();
    await startRun();
    expect(jobGets()).toBe(0);
    await advance(999);
    expect(jobGets()).toBe(0);
    await advance(1);
    expect(jobGets()).toBe(1);
    expect(GET).toHaveBeenLastCalledWith('/jobs/{id}', expect.objectContaining({ params: { path: { id: 'job-0001' } } }));
    expect(screen.getByTestId('job-status')).toHaveTextContent('Running · Loading');
    expect(screen.getByTestId('job-best')).toHaveTextContent('No valid schedule yet');

    await advance(3000);
    expect(jobGets()).toBe(4);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Running · Improving');
    expect(screen.getByTestId('job-elapsed')).toHaveTextContent('0:04');
    expect(screen.getByTestId('job-iterations')).toHaveTextContent('1000');
    expect(screen.getByTestId('job-best')).toHaveTextContent('3500 penalty points');
  });

  it('draws one dot per sample that has a cost, and none before the first', async () => {
    await mount();
    await startRun();
    await advance(1000); // poll 1: no cost yet
    expect(screen.queryByTestId('cost-chart')).toBeNull();
    await advance(4000); // polls 2..5: four costs
    expect(screen.getAllByTestId('cost-dot')).toHaveLength(4);
    expect(screen.getByTestId('cost-line').getAttribute('d')?.match(/L/g)).toHaveLength(3);
  });

  it('stops polling when the job succeeds, and Start works again', async () => {
    wire((n) => ({ data: job(n === 1 ? 5 : 10) }));
    await mount();
    await startRun();
    await advance(2000);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Succeeded');
    const calls = jobGets();
    await advance(5000);
    expect(jobGets()).toBe(calls);
    expect(startBtn()).toBeEnabled();
    expect(screen.getByRole('button', { name: 'Cancel' })).toBeDisabled();
  });

  it('shows why a job failed', async () => {
    wire(() => ({ data: { ...job(3), status: 'failed', error: { code: 'INFEASIBLE', message: 'no valid schedule exists' } } }));
    await mount();
    await startRun();
    await advance(1000);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Failed');
    expect(screen.getByRole('alert')).toHaveTextContent('INFEASIBLE: no valid schedule exists');
  });

  it('links to Results for this job only once it has succeeded', async () => {
    wire((n) => ({ data: job(n === 1 ? 5 : 10) }));
    await mount();
    expect(screen.queryByRole('link', { name: 'View results' })).toBeNull();
    await startRun();
    await advance(1000);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Running');
    expect(screen.queryByRole('link', { name: 'View results' })).toBeNull();
    await advance(1000);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Succeeded');
    expect(screen.getByRole('link', { name: 'View results' })).toHaveAttribute('href', '/results?job_id=job-0001');
  });

  it('shows no Results link and no error text for a job that succeeded', async () => {
    wire(() => ({ data: job(10) }));
    await mount();
    await startRun();
    await advance(1000);
    expect(screen.queryByRole('alert')).toBeNull();
    expect(screen.queryByTestId('job-outcome')).toBeNull();
  });

  it('shows the error envelope of a cancelled job when the API sends one', async () => {
    wire(() => ({ data: { ...job(3), status: 'cancelled', cancel_requested: true, error: { code: 'INTERNAL', code_value: 6, message: 'engine stopped on request' } } }));
    await mount();
    await startRun();
    await advance(1000);
    expect(screen.getByTestId('job-status')).toHaveTextContent('Cancelled');
    expect(screen.getByRole('alert')).toHaveTextContent('INTERNAL: engine stopped on request');
    expect(screen.queryByRole('link', { name: 'View results' })).toBeNull();
  });

  it('says plainly that a cancelled job has no schedule when the API sends no error (the spec leaves it null)', async () => {
    wire(() => ({ data: job(3, { status: 'cancelled', cancel_requested: true }) }));
    await mount();
    await startRun();
    await advance(1000);
    expect(screen.getByTestId('job-outcome')).toHaveTextContent('The job was cancelled. No schedule was produced.');
    expect(screen.queryByRole('link', { name: 'View results' })).toBeNull();
  });

  it('shows the API error when the job cannot be created', async () => {
    POST.mockImplementation(() => Promise.resolve({ error: { error: { code: 'INVALID_ARGUMENT', message: 'seed must be at most 18446744073709551615' } } }));
    await mount();
    await startRun();
    expect(screen.getByRole('alert')).toHaveTextContent('Could not start the job: INVALID_ARGUMENT: seed must be at most');
    expect(startBtn()).toBeEnabled();
  });

  it('retries a failed poll, then gives up after three failures in a row', async () => {
    wire(() => Promise.reject(new Error('network down')));
    GET.mockImplementation((path: string) => (path === '/profiles' ? Promise.resolve({ data: { items } }) : Promise.reject(new Error('network down'))));
    await mount();
    await startRun();
    await advance(1000);
    expect(screen.getByRole('alert')).toHaveTextContent('Retrying');
    await advance(2000);
    expect(jobGets()).toBe(3);
    expect(screen.getByRole('alert')).toHaveTextContent('Gave up after 3 tries');
    await advance(5000);
    expect(jobGets()).toBe(3);
  });

  it('stops polling when the page is left', async () => {
    await mount();
    await startRun();
    await advance(2000);
    const calls = jobGets();
    cleanup();
    await advance(5000);
    expect(jobGets()).toBe(calls);
  });
});

describe('cancel', () => {
  it('posts the cancel, shows Cancelling…, and stops polling once the job reports cancelled', async () => {
    wire((n) => ({ data: n >= 3 ? job(2, { status: 'cancelled', cancel_requested: true }) : job(n) }));
    await mount();
    await startRun();
    await advance(1000);
    await act(async () => {
      fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    });
    expect(POST).toHaveBeenCalledWith('/jobs/{id}/cancel', { params: { path: { id: 'job-0001' } } });
    expect(screen.getByRole('button', { name: 'Cancelling…' })).toBeDisabled();
    await advance(2000); // the next polls: running, then cancelled
    expect(screen.getByTestId('job-status')).toHaveTextContent('Cancelled');
    const calls = jobGets();
    await advance(5000);
    expect(jobGets()).toBe(calls);
    expect(cancelPosts()).toBe(1);
    expect(startBtn()).toBeEnabled();
  });

  it('is disabled when nothing is running', async () => {
    await mount();
    expect(screen.getByRole('button', { name: 'Cancel' })).toBeDisabled();
  });

  it('reports a cancel that the API refused', async () => {
    await mount();
    await startRun();
    POST.mockImplementation(() => Promise.resolve({ error: { error: { code: 'NOT_FOUND', message: 'job does not exist' } } }));
    await act(async () => {
      fireEvent.click(screen.getByRole('button', { name: 'Cancel' }));
    });
    expect(screen.getByRole('alert')).toHaveTextContent('Could not cancel: NOT_FOUND: job does not exist');
  });
});

describe('time limit', () => {
  it('asks for a cancel once, when the limit passes, and says so', async () => {
    await mount();
    fireEvent.change(limitBox(), { target: { value: '3' } });
    await startRun();
    await advance(2000);
    expect(cancelPosts()).toBe(0);
    await advance(1000);
    expect(cancelPosts()).toBe(1);
    expect(screen.getByText(/Time limit reached/)).toBeInTheDocument();
    await advance(3000); // the job keeps running in the mock until it reports cancelled
    expect(cancelPosts()).toBe(1);
  });

  it('is not sent to the server', async () => {
    await mount();
    fireEvent.change(limitBox(), { target: { value: '3' } });
    await startRun();
    const body = (POST.mock.calls[0]![1] as { body: Record<string, unknown> }).body;
    expect(Object.keys(body).sort()).toEqual(['profile_id', 'seed']);
  });
});
