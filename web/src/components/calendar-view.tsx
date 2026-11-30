import type { Schedule } from '@/api';
import { dateOfDay, monthGrid, monthsCovering, monthTitle, parseIso, WEEKDAY_HEADERS } from '@/lib/calendar';

/**
 * A month grid per month the schedule touches. A shooting day (a day with scenes) has a
 * border and says "Day N" and its scene count in words, so it does not rely on colour.
 */
export function CalendarView({ schedule, startDate, onSelectDay }: { schedule: Schedule; startDate: string; onSelectDay: (day: number) => void }) {
  const dated = schedule.days.map((d) => ({ ...d, iso: d.date ?? dateOfDay(startDate, d.day) }));
  const byDate = new Map(dated.flatMap((d) => (d.iso ? [[d.iso, d] as const] : [])));
  const isos = dated.flatMap((d) => (d.iso ? [d.iso] : [])).sort();
  const first = isos[0];
  const last = isos[isos.length - 1];
  const months = first && last ? monthsCovering(first, last) : [];
  const violationDays = new Set(schedule.violations.flatMap((v) => (v.day === undefined ? [] : [v.day])));

  if (months.length === 0) return <p className="text-sm text-slate-600 dark:text-slate-400">This schedule has no dated days.</p>;

  return (
    <div className="space-y-5">
      <p className="text-xs text-slate-600 dark:text-slate-400">
        Boxed days are shooting days. Select one to open its day view.
      </p>
      {months.map((ym) => (
        <table key={`${ym.year}-${ym.month}`} className="w-full table-fixed border-collapse text-sm">
          <caption className="pb-2 text-left text-sm font-semibold">{monthTitle(ym)}</caption>
          <thead>
            <tr>
              {WEEKDAY_HEADERS.map((w) => (
                <th key={w} scope="col" className="px-1 py-1 text-left text-xs font-semibold text-slate-600 dark:text-slate-400">{w}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {monthGrid(ym).map((week, wi) => (
              <tr key={wi}>
                {week.map((iso, ci) => {
                  if (!iso) return <td key={ci} className="border border-transparent p-1" />;
                  const dom = parseIso(iso)?.day ?? 0;
                  const d = byDate.get(iso);
                  const shoots = d !== undefined && d.entries.length > 0;
                  if (!d) {
                    return (
                      <td key={ci} className="h-16 border border-slate-100 p-1 align-top text-slate-400 dark:border-slate-900 dark:text-slate-600">{dom}</td>
                    );
                  }
                  if (!shoots) {
                    return (
                      <td key={ci} className="h-16 border border-slate-200 p-1 align-top dark:border-slate-800">
                        <div>{dom}</div>
                        <div className="text-xs text-slate-600 dark:text-slate-400">No shoot</div>
                      </td>
                    );
                  }
                  return (
                    <td key={ci} className="h-16 border-2 border-slate-900 bg-slate-100 p-0 align-top dark:border-slate-100 dark:bg-slate-900" data-testid="shoot-day">
                      <button type="button" onClick={() => onSelectDay(d.day)} className="block h-full w-full p-1 text-left hover:bg-slate-200 dark:hover:bg-slate-800">
                        <span className="block font-semibold">{dom}</span>
                        <span className="block text-xs">Day {d.day + 1}</span>
                        <span className="block text-xs">{d.entries.length} {d.entries.length === 1 ? 'scene' : 'scenes'}</span>
                        {violationDays.has(d.day) ? <span className="block text-xs font-semibold text-red-800 dark:text-red-300">⚠ Violation</span> : null}
                      </button>
                    </td>
                  );
                })}
              </tr>
            ))}
          </tbody>
        </table>
      ))}
    </div>
  );
}
