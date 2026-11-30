import { render, screen } from '@testing-library/react';
import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { Instance } from '@/api';
import sample from '../../mock/data/sample-instance.json';
import { ProductionView } from './production-view';

const GET = vi.fn();
vi.mock('@/api/client', () => ({ api: { GET: (...args: unknown[]) => GET(...args) } }));

const instance = sample as unknown as Instance;

// Braces matter: a function returned from a hook is run by Vitest as its teardown, and mockReset() returns the mock.
beforeEach(() => {
  GET.mockReset();
});

describe('ProductionView', () => {
  it('asks for GET /instance, then lists the scenes', async () => {
    GET.mockResolvedValue({ data: instance });
    render(<ProductionView />);
    expect(screen.getByRole('status')).toHaveTextContent('Loading');

    expect(await screen.findAllByRole('rowheader')).toHaveLength(instance.scenes.length);
    expect(GET).toHaveBeenCalledWith('/instance', expect.anything());
    expect(screen.getByText(`${instance.scenes.length} scenes over ${instance.day_count} days`)).toBeInTheDocument();
  });

  it('shows the API error code and message', async () => {
    GET.mockResolvedValue({ error: { error: { code: 'NOT_FOUND', code_value: 2, message: 'no instance' } } });
    render(<ProductionView />);
    expect(await screen.findByRole('alert')).toHaveTextContent('NOT_FOUND: no instance');
  });

  it('shows a readable message when the API cannot be reached', async () => {
    GET.mockRejectedValue(new TypeError('fetch failed'));
    render(<ProductionView />);
    expect(await screen.findByRole('alert')).toHaveTextContent('Could not reach the API (fetch failed)');
  });
});
