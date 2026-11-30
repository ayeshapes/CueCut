import type { Actor, Location, Scene } from '@/api';

/** Script length as pages and eighths: 8 -> "1", 10 -> "1 2/8", 3 -> "3/8". */
export function formatPages(eighths: number): string {
  const whole = Math.floor(eighths / 8);
  const rest = eighths % 8;
  if (rest === 0) return String(whole);
  return whole === 0 ? `${rest}/8` : `${whole} ${rest}/8`;
}

const HEADERS = ['Scene', 'Description', 'Location', 'Actors', 'Int/Ext', 'Day/Night', 'Pages', 'Duration (min)', 'Priority', 'Depends on'];

export function SceneTable({
  scenes,
  locations,
  actors,
}: {
  scenes: readonly Scene[];
  locations: readonly Location[];
  actors: readonly Actor[];
}) {
  // A name is optional in the API; fall back to the id so a row is never blank.
  const locationName = new Map(locations.map((l) => [l.id, l.name ?? l.id]));
  const actorName = new Map(actors.map((a) => [a.id, a.name ?? a.id]));

  return (
    <div className="overflow-x-auto rounded-lg border border-slate-200 dark:border-slate-800">
      <table className="w-full min-w-[56rem] border-collapse text-left text-sm">
        <caption className="sr-only">Scenes in shooting-script order</caption>
        <thead className="bg-slate-50 text-xs uppercase tracking-wide text-slate-600 dark:bg-slate-900 dark:text-slate-400">
          <tr>
            {HEADERS.map((h) => (
              <th key={h} scope="col" className="px-3 py-2 font-semibold whitespace-nowrap">
                {h}
              </th>
            ))}
          </tr>
        </thead>
        <tbody className="divide-y divide-slate-200 dark:divide-slate-800">
          {scenes.map((s) => (
            <tr key={s.id}>
              <th scope="row" className="px-3 py-2 font-mono font-medium whitespace-nowrap">
                {s.id}
              </th>
              <td className="px-3 py-2">{s.description ?? ''}</td>
              <td className="px-3 py-2">{locationName.get(s.location_id) ?? s.location_id}</td>
              <td className="px-3 py-2">{s.actor_ids.map((id) => actorName.get(id) ?? id).join(', ')}</td>
              <td className="px-3 py-2">{s.interior_exterior === 'INTERIOR' ? 'INT' : 'EXT'}</td>
              <td className="px-3 py-2">{s.day_night === 'DAY' ? 'Day' : 'Night'}</td>
              <td className="px-3 py-2 tabular-nums">{formatPages(s.page_eighths)}</td>
              <td className="px-3 py-2 tabular-nums">{s.duration_minutes}</td>
              <td className="px-3 py-2 tabular-nums">{s.priority}</td>
              <td className="px-3 py-2 font-mono">{(s.dependencies ?? []).join(', ')}</td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
