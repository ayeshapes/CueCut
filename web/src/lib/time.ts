/** Minutes after midnight as "HH:MM". 480 -> "08:00", 1440 (end of day) -> "24:00". Integers only. */
export function formatMinute(minute: number): string {
  if (!Number.isInteger(minute) || minute < 0 || minute > 1440) {
    throw new RangeError(`minute out of range: ${minute}`);
  }
  const mm = minute % 60;
  const hh = (minute - mm) / 60;
  return `${String(hh).padStart(2, '0')}:${String(mm).padStart(2, '0')}`;
}

/** Half-open span as text: (480, 630) -> "08:00 to 10:30". */
export function formatTimeRange(start: number, end: number): string {
  return `${formatMinute(start)} to ${formatMinute(end)}`;
}

const WEEKDAYS = ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'] as const;
const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'] as const;

/** "2026-12-07" -> "Mon 7 Dec 2026". Pure calendar arithmetic (UTC), so no time-zone shift. Returns the input if it is not a date. */
export function formatDate(iso: string): string {
  const m = /^(\d{4})-(\d{2})-(\d{2})$/.exec(iso);
  if (!m) return iso;
  const [y, mo, d] = [Number(m[1]), Number(m[2]), Number(m[3])];
  const dt = new Date(Date.UTC(y, mo - 1, d));
  if (dt.getUTCFullYear() !== y || dt.getUTCMonth() !== mo - 1 || dt.getUTCDate() !== d) return iso;
  return `${WEEKDAYS[dt.getUTCDay()]} ${d} ${MONTHS[mo - 1]} ${y}`;
}

/** "1 h 30 min", "45 min", "2 h". Integer minutes only. */
export function formatDuration(minutes: number): string {
  if (!Number.isInteger(minutes) || minutes < 0) throw new RangeError(`duration must be a non-negative integer: ${minutes}`);
  const mm = minutes % 60;
  const hh = (minutes - mm) / 60;
  if (hh === 0) return `${mm} min`;
  return mm === 0 ? `${hh} h` : `${hh} h ${mm} min`;
}
