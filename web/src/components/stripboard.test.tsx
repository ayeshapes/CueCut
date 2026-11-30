import { render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { Instance, Schedule } from '@/api';
import instanceJson from '../../mock/data/sample-instance.json';
import scheduleJson from '../../mock/data/sample-schedule.json';
import { Stripboard } from './stripboard';

const instance = instanceJson as unknown as Instance;
const schedule = scheduleJson as unknown as Schedule;

function board(s: Schedule = schedule) {
  return render(<Stripboard schedule={s} locations={instance.locations} actors={instance.actors} scenes={instance.scenes} />);
}

describe('Stripboard', () => {
  it('renders one strip per scene, grouped under a header per day', () => {
    board();
    expect(screen.getAllByTestId('strip')).toHaveLength(schedule.total_scenes);
    expect(screen.getAllByRole('heading', { level: 2, name: /^Day / })).toHaveLength(schedule.day_count);
    const day0 = screen.getByRole('heading', { name: /Day 1/ }).closest('section')!;
    expect(within(day0).getAllByTestId('strip')).toHaveLength(3);
  });

  it('puts the day number and date in the day header', () => {
    board();
    expect(screen.getByRole('heading', { name: /Day 1.*Mon 7 Dec 2026/ })).toBeInTheDocument();
    expect(screen.getByRole('heading', { name: /Day 7.*Sun 13 Dec 2026/ })).toBeInTheDocument();
  });

  it('shows the time range from integer minutes', () => {
    board();
    const strip = screen.getByText('S04').closest('li')!;
    expect(within(strip).getByText('08:00 to 10:30')).toBeInTheDocument();
  });

  it('shows the location code on every strip, so colour is never the only cue', () => {
    board();
    for (const strip of screen.getAllByTestId('strip')) {
      expect(strip.textContent).toMatch(/L0[123]/);
    }
    const strip = screen.getByText('S01').closest('li')!;
    expect(within(strip).getByText('L02')).toBeInTheDocument();
  });

  it('has a legend with a code and name for each location used', () => {
    board();
    const items = screen.getAllByTestId('legend-item');
    expect(items.map((i) => i.textContent)).toEqual(['L01Stage 4 Studio', 'L02Maple Diner', 'L03Riverside Park']);
  });

  it('marks locked scenes with a lock icon and no others', () => {
    board();
    expect(screen.getAllByRole('img', { name: 'Locked' })).toHaveLength(1);
    const strip = screen.getByText('S05').closest('li')!;
    expect(within(strip).getByRole('img', { name: 'Locked' })).toBeInTheDocument();
  });

  it('shows actor chips by name, falling back to the id', () => {
    render(
      <Stripboard
        schedule={{
          ...schedule,
          days: [{ day: 0, entries: [{ scene_id: 'S1', location_id: 'LX', actor_ids: ['A01', 'A99'], start_minute: 0, end_minute: 1440, locked: false }] }],
        }}
        locations={instance.locations}
        actors={instance.actors}
        scenes={[]}
      />,
    );
    const chips = within(screen.getByRole('list', { name: 'Actors' })).getAllByRole('listitem');
    expect(chips.map((c) => c.textContent)).toEqual(['Mara Quinn', 'A99']);
    expect(screen.getByText('00:00 to 24:00')).toBeInTheDocument();
    // An unknown location still gets a code and a legend row.
    expect(screen.getAllByText('LX').length).toBeGreaterThanOrEqual(2);
  });

  it('says so for a day with no scenes', () => {
    board({ ...schedule, days: [{ day: 0, date: '2026-12-07', entries: [] }] });
    expect(screen.getByText('No scenes scheduled.')).toBeInTheDocument();
  });
});

describe('Stripboard invariants on the sample schedule', () => {
  it('every scene id appears exactly once', () => {
    board();
    const ids = screen.getAllByTestId('strip').map((s) => s.getAttribute('data-scene'));
    expect(new Set(ids).size).toBe(ids.length);
    expect([...ids].sort()).toEqual(instance.scenes.map((s) => s.id).sort());
    // And once in the text a reader sees: one id cell per strip.
    for (const id of instance.scenes.map((s) => s.id)) {
      expect(screen.getAllByText(id, { selector: 'span.font-mono' })).toHaveLength(1);
    }
  });

  it('shows as many lock markers as there are locked scenes', () => {
    board();
    const locked = schedule.days.flatMap((d) => d.entries).filter((e) => e.locked);
    expect(locked.length).toBeGreaterThan(0);
    expect(screen.getAllByRole('img', { name: 'Locked' })).toHaveLength(locked.length);
  });
});
