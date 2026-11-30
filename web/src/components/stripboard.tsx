import type { Actor, Location, Schedule, Scene, SceneEntry, Violation } from '@/api';
import { violationsFor } from '@/lib/schedule-view';
import { formatDate, formatTimeRange } from '@/lib/time';

// One entry per location, assigned by position in instance.locations so a location keeps its colour.
// Full class names (no string building) so Tailwind sees them. Text stays slate: colour never carries meaning alone.
const PALETTE = [
  { bar: 'bg-sky-500', strip: 'bg-sky-50 dark:bg-sky-950/40', badge: 'bg-sky-200 text-sky-950 dark:bg-sky-800 dark:text-sky-50' },
  { bar: 'bg-amber-500', strip: 'bg-amber-50 dark:bg-amber-950/40', badge: 'bg-amber-200 text-amber-950 dark:bg-amber-800 dark:text-amber-50' },
  { bar: 'bg-emerald-500', strip: 'bg-emerald-50 dark:bg-emerald-950/40', badge: 'bg-emerald-200 text-emerald-950 dark:bg-emerald-800 dark:text-emerald-50' },
  { bar: 'bg-rose-500', strip: 'bg-rose-50 dark:bg-rose-950/40', badge: 'bg-rose-200 text-rose-950 dark:bg-rose-800 dark:text-rose-50' },
  { bar: 'bg-violet-500', strip: 'bg-violet-50 dark:bg-violet-950/40', badge: 'bg-violet-200 text-violet-950 dark:bg-violet-800 dark:text-violet-50' },
  { bar: 'bg-teal-500', strip: 'bg-teal-50 dark:bg-teal-950/40', badge: 'bg-teal-200 text-teal-950 dark:bg-teal-800 dark:text-teal-50' },
  { bar: 'bg-orange-500', strip: 'bg-orange-50 dark:bg-orange-950/40', badge: 'bg-orange-200 text-orange-950 dark:bg-orange-800 dark:text-orange-50' },
  { bar: 'bg-fuchsia-500', strip: 'bg-fuchsia-50 dark:bg-fuchsia-950/40', badge: 'bg-fuchsia-200 text-fuchsia-950 dark:bg-fuchsia-800 dark:text-fuchsia-50' },
] as const;

export type Lookups = ReturnType<typeof makeLookups>;

export function makeLookups(locations: readonly Location[], actors: readonly Actor[], scenes: readonly Scene[]) {
  const colourOf = new Map(locations.map((l, i) => [l.id, PALETTE[i % PALETTE.length]]));
  return {
    colour: (locationId: string) => colourOf.get(locationId) ?? PALETTE[0],
    locationName: new Map(locations.map((l) => [l.id, l.name ?? l.id])),
    actorName: new Map(actors.map((a) => [a.id, a.name ?? a.id])),
    description: new Map(scenes.map((s) => [s.id, s.description])),
    locationIds: locations.map((l) => l.id),
  };
}

function LockIcon() {
  return (
    <svg role="img" aria-label="Locked" viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <title>Locked</title>
      <rect x="5" y="11" width="14" height="10" rx="2" />
      <path d="M8 11V7a4 4 0 0 1 8 0v4" />
    </svg>
  );
}

/** One scene on the board. A strip with violations is outlined and also says "Violation" in words. */
export function Strip({
  entry,
  lookups,
  violations = [],
  overlapsPrevious = false,
}: {
  entry: SceneEntry;
  lookups: Lookups;
  violations?: readonly Violation[];
  overlapsPrevious?: boolean;
}) {
  const c = lookups.colour(entry.location_id);
  const desc = lookups.description.get(entry.scene_id);
  const flagged = violations.length > 0;
  return (
    <li
      id={`strip-${entry.scene_id}`}
      data-testid="strip"
      data-scene={entry.scene_id}
      data-violation={flagged ? 'true' : undefined}
      className={`flex flex-wrap items-center gap-x-4 gap-y-1 py-2 pr-3 ${c.strip} ${flagged ? 'outline-2 -outline-offset-2 outline-red-600 dark:outline-red-400' : ''}`}
    >
      <span aria-hidden="true" className={`w-1.5 self-stretch ${c.bar}`} />
      <span className="w-14 font-mono text-sm font-semibold">{entry.scene_id}</span>
      <span className={`rounded px-1.5 py-0.5 font-mono text-xs font-semibold ${c.badge}`} title={lookups.locationName.get(entry.location_id) ?? entry.location_id}>
        {entry.location_id}
      </span>
      <span className="text-sm tabular-nums">{formatTimeRange(entry.start_minute, entry.end_minute)}</span>
      {flagged ? (
        <span className="rounded bg-red-700 px-1.5 py-0.5 text-xs font-semibold text-white dark:bg-red-300 dark:text-red-950">⚠ Violation</span>
      ) : null}
      {overlapsPrevious ? <span className="text-xs font-semibold text-red-800 dark:text-red-300">Overlaps previous scene</span> : null}
      {desc ? <span className="min-w-0 flex-1 truncate text-sm text-slate-700 dark:text-slate-300">{desc}</span> : <span className="flex-1" />}
      <ul aria-label="Actors" className="flex flex-wrap gap-1">
        {entry.actor_ids.map((id) => (
          <li key={id} className="rounded-full border border-slate-300 bg-white px-2 py-0.5 text-xs dark:border-slate-600 dark:bg-slate-900">
            {lookups.actorName.get(id) ?? id}
          </li>
        ))}
      </ul>
      <span className="flex w-5 justify-center text-slate-700 dark:text-slate-300">{entry.locked ? <LockIcon /> : null}</span>
    </li>
  );
}

/** Colour key. Lists only locations that appear on the board; an id the instance does not know still gets a row. */
export function LocationLegend({ schedule, lookups }: { schedule: Schedule; lookups: Lookups }) {
  const used = [...new Set(schedule.days.flatMap((d) => d.entries.map((e) => e.location_id)))];
  const ids = [...lookups.locationIds.filter((id) => used.includes(id)), ...used.filter((id) => !lookups.locationIds.includes(id))];
  return (
    <section aria-labelledby="stripboard-legend" className="rounded-lg border border-slate-200 px-3 py-2 dark:border-slate-800">
      <h2 id="stripboard-legend" className="text-xs font-semibold uppercase tracking-wide text-slate-600 dark:text-slate-400">
        Locations
      </h2>
      <ul className="mt-2 flex flex-wrap gap-x-5 gap-y-1 text-sm">
        {ids.map((id) => (
          <li key={id} className="flex items-center gap-2" data-testid="legend-item">
            <span aria-hidden="true" className={`inline-block h-3 w-3 rounded-sm ${lookups.colour(id).bar}`} />
            <span className="font-mono font-medium">{id}</span>
            <span>{lookups.locationName.get(id) ?? id}</span>
          </li>
        ))}
      </ul>
    </section>
  );
}

export function Stripboard({
  schedule,
  locations,
  actors,
  scenes,
  onSelectDay,
}: {
  schedule: Schedule;
  locations: readonly Location[];
  actors: readonly Actor[];
  scenes: readonly Scene[];
  /** When given, each day header is a button that opens that day. */
  onSelectDay?: (day: number) => void;
}) {
  const lookups = makeLookups(locations, actors, scenes);
  return (
    <div className="space-y-4">
      <LocationLegend schedule={schedule} lookups={lookups} />
      {schedule.days.map((day) => (
        <section key={day.day} aria-labelledby={`day-${day.day}`} className="overflow-hidden rounded-lg border border-slate-200 dark:border-slate-800">
          <h2 id={`day-${day.day}`} className="flex flex-wrap items-baseline gap-x-3 bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">
            {onSelectDay ? (
              <button type="button" onClick={() => onSelectDay(day.day)} className="underline decoration-dotted underline-offset-4 hover:decoration-solid">
                Day {day.day + 1}
              </button>
            ) : (
              <span>Day {day.day + 1}</span>
            )}
            {day.date ? <span className="font-normal text-slate-700 dark:text-slate-300">{formatDate(day.date)}</span> : null}
            <span className="ml-auto text-xs font-normal text-slate-600 dark:text-slate-400">
              {day.entries.length} {day.entries.length === 1 ? 'scene' : 'scenes'}
            </span>
          </h2>
          {day.entries.length === 0 ? (
            <p className="px-3 py-3 text-sm text-slate-600 dark:text-slate-400">No scenes scheduled.</p>
          ) : (
            <ol className="divide-y divide-slate-200 dark:divide-slate-800">
              {day.entries.map((e) => (
                <Strip key={e.scene_id} entry={e} lookups={lookups} violations={violationsFor(schedule.violations, e.scene_id, day.day)} />
              ))}
            </ol>
          )}
        </section>
      ))}
    </div>
  );
}
