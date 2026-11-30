import { fireEvent, render, screen } from '@testing-library/react';
import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { Instance, Schedule } from '@/api';
import instanceJson from '../../mock/data/sample-instance.json';
import scheduleJson from '../../mock/data/sample-schedule.json';
import { ResultsView } from './results-view';

const GET = vi.fn();
vi.mock('@/api/client', () => ({ api: { GET: (...args: unknown[]) => GET(...args) } }));

const instance = instanceJson as unknown as Instance;
const schedule = scheduleJson as unknown as Schedule;

beforeEach(() => {
  GET.mockReset();
});

describe('ResultsView', () => {
  it('loads the instance and the committed schedule, then shows the stripboard', async () => {
    GET.mockImplementation((path: string) => Promise.resolve({ data: path === '/instance' ? instance : schedule }));
    render(<ResultsView />);
    expect(screen.getByRole('status')).toHaveTextContent('Loading');
    expect(await screen.findAllByTestId('strip')).toHaveLength(schedule.total_scenes);
    expect(GET).toHaveBeenCalledWith('/instance', expect.anything());
    expect(GET).toHaveBeenCalledWith('/schedule', expect.anything());
  });

  it('asks for the schedule of a job when given its id, and says so', async () => {
    GET.mockImplementation((path: string) => Promise.resolve({ data: path === '/instance' ? instance : schedule }));
    render(<ResultsView jobId="job-0007" />);
    await screen.findAllByTestId('strip');
    expect(GET).toHaveBeenCalledWith('/schedule', expect.objectContaining({ params: { query: { job_id: 'job-0007' } } }));
    expect(screen.getByText(/from job job-0007/)).toBeInTheDocument();
  });

  it('asks for the committed schedule, with no job_id, when not given one', async () => {
    GET.mockImplementation((path: string) => Promise.resolve({ data: path === '/instance' ? instance : schedule }));
    render(<ResultsView />);
    await screen.findAllByTestId('strip');
    expect(GET).toHaveBeenCalledWith('/schedule', expect.objectContaining({ params: { query: {} } }));
    expect(screen.queryByText(/from job/)).toBeNull();
  });

  it('shows the API error code and message', async () => {
    GET.mockImplementation((path: string) =>
      Promise.resolve(path === '/schedule' ? { error: { error: { code: 'NOT_FOUND', code_value: 2, message: 'no committed schedule' } } } : { data: instance }),
    );
    render(<ResultsView />);
    expect(await screen.findByRole('alert')).toHaveTextContent('NOT_FOUND: no committed schedule');
  });

  it('shows a readable message when the API cannot be reached', async () => {
    GET.mockRejectedValue(new TypeError('fetch failed'));
    render(<ResultsView />);
    expect(await screen.findByRole('alert')).toHaveTextContent('Could not reach the API (fetch failed)');
  });
});

describe('ResultsView dev switch', () => {
  it('loads the sample with a violation so the panel can be seen, and switches back', async () => {
    GET.mockImplementation((path: string) => Promise.resolve({ data: path === '/instance' ? instance : schedule }));
    render(<ResultsView />);
    await screen.findAllByTestId('strip');
    expect(screen.queryAllByTestId('violation')).toHaveLength(0);

    fireEvent.change(screen.getByLabelText('Schedule source (dev only)'), { target: { value: 'violation-sample' } });
    const items = await screen.findAllByTestId('violation');
    expect(items[0]).toHaveAttribute('data-scene', 'S11');

    fireEvent.change(screen.getByLabelText('Schedule source (dev only)'), { target: { value: 'committed' } });
    expect(screen.queryAllByTestId('violation')).toHaveLength(0);
  });
});
