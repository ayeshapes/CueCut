import { describe, expect, it } from 'vitest';
import { dateOfDay, monthGrid, monthsCovering, monthTitle, parseIso } from './calendar';

describe('calendar', () => {
  it('dateOfDay counts calendar days across month and year ends', () => {
    expect(dateOfDay('2026-12-07', 0)).toBe('2026-12-07');
    expect(dateOfDay('2026-12-30', 3)).toBe('2027-01-02');
    expect(dateOfDay('nope', 1)).toBeNull();
  });

  it('parseIso rejects dates that do not exist', () => {
    expect(parseIso('2026-02-29')).toBeNull();
    expect(parseIso('2028-02-29')).toEqual({ year: 2028, month: 2, day: 29 });
  });

  it('monthsCovering spans a year end', () => {
    expect(monthsCovering('2026-12-30', '2027-02-01').map(monthTitle)).toEqual(['December 2026', 'January 2027', 'February 2027']);
    expect(monthsCovering('2026-12-07', '2026-12-13')).toHaveLength(1);
  });

  it('monthGrid starts on Monday and pads to whole weeks', () => {
    const weeks = monthGrid({ year: 2026, month: 12 }); // 1 Dec 2026 is a Tuesday
    expect(weeks.every((w) => w.length === 7)).toBe(true);
    expect(weeks[0]?.[0]).toBeNull();
    expect(weeks[0]?.[1]).toBe('2026-12-01');
    expect(weeks.flat().filter((c) => c !== null)).toHaveLength(31);
    expect(weeks[1]?.[0]).toBe('2026-12-07');
  });
});
