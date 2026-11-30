import { describe, expect, it } from 'vitest';
import { chartGeometry, formatElapsed } from './run-chart';

const BOX = { width: 600, height: 220, left: 56, right: 16, top: 16, bottom: 40 };

describe('chartGeometry', () => {
  it('maps the best cost to the top-left and the lowest cost to the bottom, in integer pixels', () => {
    const g = chartGeometry(
      [
        { ms: 2000, value: 4000 },
        { ms: 4000, value: 3000 },
      ],
      BOX,
    );
    expect(g.yMax).toBe(4000);
    expect(g.yMin).toBe(3000);
    expect(g.xMaxSeconds).toBe(4);
    expect(g.plot).toEqual({ x0: 56, y0: 16, x1: 584, y1: 180 });
    expect(g.dots.map((d) => [d.x, d.y])).toEqual([
      [56 + 264, 16], // highest cost at the top
      [584, 180], // lowest cost at the bottom, at the right edge
    ]);
    expect(g.path).toBe('M320 16 L584 180');
    for (const d of g.dots) expect(Number.isInteger(d.x) && Number.isInteger(d.y)).toBe(true);
  });

  it('sorts by time and never slopes up for a non-increasing series', () => {
    const g = chartGeometry(
      [
        { ms: 3000, value: 10 },
        { ms: 1000, value: 30 },
        { ms: 2000, value: 20 },
      ],
      BOX,
    );
    expect(g.dots.map((d) => d.ms)).toEqual([1000, 2000, 3000]);
    const ys = g.dots.map((d) => d.y);
    expect([...ys].sort((a, b) => a - b)).toEqual([...ys].sort((a, b) => a - b));
    expect(ys[0]!).toBeLessThan(ys[1]!);
    expect(ys[1]!).toBeLessThan(ys[2]!);
  });

  it('puts a flat series on the middle line and gives one point an axis', () => {
    const g = chartGeometry([{ ms: 0, value: 500 }], BOX);
    expect(g.dots).toHaveLength(1);
    expect(g.dots[0]!.y).toBe(16 + 82);
    expect(g.xMaxSeconds).toBe(1);
    expect(g.path).toBe('M56 98');
  });

  it('is empty for no points', () => {
    expect(chartGeometry([], BOX).path).toBe('');
  });
});

describe('formatElapsed', () => {
  it.each([
    [0, '0:00'],
    [999, '0:00'],
    [1000, '0:01'],
    [9999, '0:09'],
    [65000, '1:05'],
    [3600000, '60:00'],
  ])('%i ms is %s', (ms, text) => expect(formatElapsed(ms)).toBe(text));

  it.each([-1, 1.5])('rejects %s', (ms) => expect(() => formatElapsed(ms)).toThrow(RangeError));
});
