import { describe, expect, it } from 'vitest';
import { formatDate, formatMinute, formatTimeRange } from './time';

describe('formatMinute', () => {
  it.each([
    [0, '00:00'],
    [5, '00:05'],
    [480, '08:00'],
    [630, '10:30'],
    [1439, '23:59'],
    [1440, '24:00'],
  ])('%i is %s', (m, text) => expect(formatMinute(m)).toBe(text));

  it.each([-1, 1441, 1.5, NaN])('rejects %s', (m) => expect(() => formatMinute(m)).toThrow(RangeError));
});

describe('formatTimeRange', () => {
  it('joins start and end', () => expect(formatTimeRange(480, 630)).toBe('08:00 to 10:30'));
});

describe('formatDate', () => {
  it('adds the weekday', () => expect(formatDate('2026-12-07')).toBe('Mon 7 Dec 2026'));
  it('handles a leap day', () => expect(formatDate('2028-02-29')).toBe('Tue 29 Feb 2028'));
  it('returns anything that is not a real date unchanged', () => {
    expect(formatDate('2026-02-30')).toBe('2026-02-30');
    expect(formatDate('soon')).toBe('soon');
  });
});
