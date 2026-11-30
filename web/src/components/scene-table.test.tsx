import { render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { Instance } from '@/api';
import sample from '../../mock/data/sample-instance.json';
import { formatPages, SceneTable } from './scene-table';

// The mock server's own sample: 12 scenes, some depending on others, so an id can
// legitimately appear in another row's "Depends on" cell.
const instance = sample as unknown as Instance;

describe('SceneTable', () => {
  it('renders every scene exactly once, in order', () => {
    render(<SceneTable scenes={instance.scenes} locations={instance.locations} actors={instance.actors} />);

    const ids = screen.getAllByRole('rowheader').map((th) => th.textContent);
    expect(ids).toEqual(instance.scenes.map((s) => s.id));
    expect(new Set(ids).size).toBe(instance.scenes.length);
    // One header row plus one row per scene.
    expect(screen.getAllByRole('row')).toHaveLength(instance.scenes.length + 1);
  });

  it('shows location and actor names rather than ids, and falls back to the id when unnamed', () => {
    render(
      <SceneTable
        scenes={[
          { id: 'S1', location_id: 'L1', actor_ids: ['A1', 'A2'], page_eighths: 10, interior_exterior: 'INTERIOR', day_night: 'DAY', duration_minutes: 60, priority: 1 },
        ]}
        locations={[{ id: 'L1', name: 'Diner', availability: [] }]}
        actors={[{ id: 'A1', name: 'Mara Quinn', availability: [] }, { id: 'A2', availability: [] }]}
      />,
    );
    const row = screen.getByRole('rowheader', { name: 'S1' }).closest('tr')!;
    expect(within(row).getByText('Diner')).toBeInTheDocument();
    expect(within(row).getByText('Mara Quinn, A2')).toBeInTheDocument();
    expect(within(row).getByText('1 2/8')).toBeInTheDocument();
  });

  it('renders an empty table body for no scenes', () => {
    render(<SceneTable scenes={[]} locations={[]} actors={[]} />);
    expect(screen.queryAllByRole('rowheader')).toHaveLength(0);
  });
});

describe('formatPages', () => {
  it.each([
    [0, '0'],
    [3, '3/8'],
    [8, '1'],
    [10, '1 2/8'],
    [11, '1 3/8'],
    [16, '2'],
  ])('%i eighths is %s', (eighths, text) => {
    expect(formatPages(eighths)).toBe(text);
  });
});
