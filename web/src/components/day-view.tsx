import type { Actor, Location, Schedule, Scene, ShootingDay } from '@/api';
import { buildTimeline, violationsFor } from '@/lib/schedule-view';
import { formatDate, formatDuration, formatTimeRange } from '@/lib/time';
import { makeLookups, Strip } from './stripboard';

/** One day's scenes in time order, with the idle gaps between them (and to the ends of the working window, when known). */
export function DayView({
  schedule,
  shootingDays,
  locations,
  actors,
  scenes,
  selectedDay,
  onSelectDay,
}: {
  schedule: Schedule;
  shootingDays: readonly ShootingDay[];
  locations: readonly Location[];
  actors: readonly Actor[];
  scenes: readonly Scene[];
  selectedDay: number;
  onSelectDay: (day: number) => void;
}) {
  const lookups = makeLookups(locations, actors, scenes);
  const day = schedule.days.find((d) => d.day === selectedDay) ?? schedule.days[0];
  const shooting = day ? shootingDays.find((s) => s.day === day.day) : undefined;
  const window =
    shooting?.working && shooting.start_minute !== undefined && shooting.end_minute !== undefined
      ? { start: shooting.start_minute, end: shooting.end_minute }
      : undefined;
  const timeline = day ? buildTimeline(day.entries, window) : [];

  return (
    <div className="space-y-3">
      <div role="group" aria-label="Choose a day" className="flex flex-wrap gap-1">
        {schedule.days.map((d) => (
          <button
            key={d.day}
            type="button"
            aria-pressed={d.day === day?.day}
            onClick={() => onSelectDay(d.day)}
            className="rounded-md border border-slate-300 px-2 py-1 text-xs aria-pressed:border-slate-900 aria-pressed:bg-slate-900 aria-pressed:text-white dark:border-slate-600 dark:aria-pressed:border-slate-100 dark:aria-pressed:bg-slate-100 dark:aria-pressed:text-slate-900"
          >
            Day {d.day + 1}
          </button>
        ))}
      </div>
      {day ? (
        <section aria-labelledby="day-view-heading" className="overflow-hidden rounded-lg border border-slate-200 dark:border-slate-800">
          <h2 id="day-view-heading" className="flex flex-wrap items-baseline gap-x-3 bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">
            <span>Day {day.day + 1}</span>
            {day.date ? <span className="font-normal text-slate-700 dark:text-slate-300">{formatDate(day.date)}</span> : null}
            {window ? (
              <span className="ml-auto text-xs font-normal text-slate-600 dark:text-slate-400">Working window {formatTimeRange(window.start, window.end)}</span>
            ) : null}
          </h2>
          {day.entries.length === 0 ? (
            <p className="px-3 py-3 text-sm text-slate-600 dark:text-slate-400">No scenes scheduled.</p>
          ) : (
            <ol className="divide-y divide-slate-200 dark:divide-slate-800">
              {timeline.map((item) =>
                item.kind === 'gap' ? (
                  <li key={`gap-${item.start}`} data-testid="gap" className="border-y border-dashed border-slate-300 px-3 py-1.5 text-xs text-slate-600 dark:border-slate-600 dark:text-slate-400">
                    Gap · <span className="tabular-nums">{formatTimeRange(item.start, item.end)}</span> · {formatDuration(item.minutes)}
                  </li>
                ) : (
                  <Strip
                    key={item.entry.scene_id}
                    entry={item.entry}
                    lookups={lookups}
                    violations={violationsFor(schedule.violations, item.entry.scene_id, day.day)}
                    overlapsPrevious={item.overlapsPrevious}
                  />
                ),
              )}
            </ol>
          )}
        </section>
      ) : (
        <p className="text-sm text-slate-600 dark:text-slate-400">This schedule has no days.</p>
      )}
    </div>
  );
}
