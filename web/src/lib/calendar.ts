// Calendar arithmetic on ISO dates ("2026-12-07"), done in UTC so no time zone can shift a day.

const MONTH_NAMES = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'] as const;
export const WEEKDAY_HEADERS = ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun'] as const;

export interface YearMonth {
  year: number;
  /** 1 to 12. */
  month: number;
}

function pad(n: number, width: number): string {
  return String(n).padStart(width, '0');
}

export function toIso(year: number, month: number, day: number): string {
  return `${pad(year, 4)}-${pad(month, 2)}-${pad(day, 2)}`;
}

/** Parses "YYYY-MM-DD"; null when it is not a real date. */
export function parseIso(iso: string): { year: number; month: number; day: number } | null {
  const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(iso);
  if (!m) return null;
  const [year, month, day] = [Number(m[1]), Number(m[2]), Number(m[3])];
  const dt = new Date(Date.UTC(year, month - 1, day));
  if (dt.getUTCFullYear() !== year || dt.getUTCMonth() !== month - 1 || dt.getUTCDate() !== day) return null;
  return { year, month, day };
}

/** Date of schedule day `dayIndex`, given the date of day 0. Null if `startIso` is not a date. */
export function dateOfDay(startIso: string, dayIndex: number): string | null {
  const p = parseIso(startIso);
  if (!p) return null;
  const dt = new Date(Date.UTC(p.year, p.month - 1, p.day + dayIndex));
  return toIso(dt.getUTCFullYear(), dt.getUTCMonth() + 1, dt.getUTCDate());
}

export function monthTitle({ year, month }: YearMonth): string {
  return `${MONTH_NAMES[month - 1]} ${year}`;
}

/** Every month from the one holding `firstIso` to the one holding `lastIso`, inclusive. */
export function monthsCovering(firstIso: string, lastIso: string): YearMonth[] {
  const a = parseIso(firstIso);
  const b = parseIso(lastIso);
  if (!a || !b) return [];
  const out: YearMonth[] = [];
  let year = a.year;
  let month = a.month;
  while (year < b.year || (year === b.year && month <= b.month)) {
    out.push({ year, month });
    month += 1;
    if (month > 12) {
      month = 1;
      year += 1;
    }
  }
  return out;
}

/** Weeks (Monday first) of ISO dates for one month; `null` pads the cells before the 1st and after the last day. */
export function monthGrid({ year, month }: YearMonth): (string | null)[][] {
  const first = new Date(Date.UTC(year, month - 1, 1));
  const lead = (first.getUTCDay() + 6) % 7; // Monday = 0
  const length = new Date(Date.UTC(year, month, 0)).getUTCDate();
  const cells: (string | null)[] = [];
  for (let i = 0; i < lead; i++) cells.push(null);
  for (let d = 1; d <= length; d++) cells.push(toIso(year, month, d));
  while (cells.length % 7 !== 0) cells.push(null);
  const weeks: (string | null)[][] = [];
  for (let i = 0; i < cells.length; i += 7) weeks.push(cells.slice(i, i + 7));
  return weeks;
}
