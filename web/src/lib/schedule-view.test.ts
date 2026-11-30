import { describe, expect, it } from 'vitest';
import type { SceneEntry, Violation } from '@/api';
import { buildTimeline, sumMoney, violationsFor } from './schedule-view';

const entry = (scene_id: string, start_minute: number, end_minute: number): SceneEntry => ({
  scene_id,
  location_id: 'L01',
  actor_ids: [],
  start_minute,
  end_minute,
  locked: false,
});

describe('buildTimeline', () => {
  it('orders entries by time whatever order they arrive in', () => {
    const t = buildTimeline([entry('B', 600, 660), entry('A', 480, 540)]);
    expect(t.flatMap((i) => (i.kind === 'scene' ? [i.entry.scene_id] : []))).toEqual(['A', 'B']);
  });

  it('puts a gap between scenes that do not touch, and none between scenes that do', () => {
    const t = buildTimeline([entry('A', 480, 540), entry('B', 540, 600), entry('C', 660, 720)]);
    expect(t.map((i) => i.kind)).toEqual(['scene', 'scene', 'gap', 'scene']);
    expect(t[2]).toEqual({ kind: 'gap', start: 600, end: 660, minutes: 60 });
  });

  it('adds the gaps before the first scene and after the last when the working window is known', () => {
    const t = buildTimeline([entry('A', 540, 600)], { start: 480, end: 1080 });
    expect(t).toEqual([
      { kind: 'gap', start: 480, end: 540, minutes: 60 },
      { kind: 'scene', entry: entry('A', 540, 600), overlapsPrevious: false },
      { kind: 'gap', start: 600, end: 1080, minutes: 480 },
    ]);
  });

  it('flags an overlap and keeps measuring from the latest end', () => {
    const t = buildTimeline([entry('A', 480, 600), entry('B', 540, 570), entry('C', 600, 660)]);
    expect(t.filter((i) => i.kind === 'scene').map((i) => i.kind === 'scene' && i.overlapsPrevious)).toEqual([false, true, false]);
    expect(t.some((i) => i.kind === 'gap')).toBe(false);
  });

  it('is empty for no entries without a window, and one window-long gap with one', () => {
    expect(buildTimeline([])).toEqual([]);
    expect(buildTimeline([], { start: 480, end: 1080 })).toEqual([{ kind: 'gap', start: 480, end: 1080, minutes: 600 }]);
  });
});

describe('sumMoney', () => {
  it('adds integer minor units', () => {
    expect(sumMoney([{ amount_minor: 1840000, currency: 'USD' }, { amount_minor: 5, currency: 'USD' }])).toEqual({ amount_minor: 1840005, currency: 'USD' });
  });
  it('refuses mixed currencies, nothing, and an unsafe sum', () => {
    expect(sumMoney([{ amount_minor: 1, currency: 'USD' }, { amount_minor: 1, currency: 'JPY' }])).toBeNull();
    expect(sumMoney([])).toBeNull();
    expect(sumMoney([{ amount_minor: Number.MAX_SAFE_INTEGER, currency: 'USD' }, { amount_minor: 1, currency: 'USD' }])).toBeNull();
  });
});

describe('violationsFor', () => {
  const v: Violation[] = [
    { constraint_tag: 'a', scene_id: 'S11', day: 3, message: 'm' },
    { constraint_tag: 'b', scene_id: 'S02', message: 'm' },
  ];
  it('matches scene and day, and a day-less violation matches any day', () => {
    expect(violationsFor(v, 'S11', 3)).toHaveLength(1);
    expect(violationsFor(v, 'S11', 2)).toHaveLength(0);
    expect(violationsFor(v, 'S02', 6)).toHaveLength(1);
    expect(violationsFor(v, 'S01', 0)).toHaveLength(0);
  });
});
