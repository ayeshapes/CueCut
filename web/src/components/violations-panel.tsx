import type { Schedule } from '@/api';

/** Plain-language list of hard-constraint violations. The matching strips are outlined and badged on the board. */
export function ViolationsPanel({ schedule }: { schedule: Schedule }) {
  const { violations } = schedule;
  return (
    <section aria-labelledby="violations-heading" className="rounded-lg border border-slate-200 dark:border-slate-800">
      <h2 id="violations-heading" className="bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">
        Violations ({violations.length})
      </h2>
      {violations.length === 0 ? (
        <p className="px-3 py-3 text-sm text-slate-600 dark:text-slate-400">No violations. Every hard constraint holds.</p>
      ) : (
        <ul className="divide-y divide-slate-200 dark:divide-slate-800">
          {violations.map((v, i) => (
            <li key={`${v.constraint_tag}-${v.scene_id}-${i}`} data-testid="violation" data-scene={v.scene_id} className="space-y-1 px-3 py-2 text-sm">
              <p className="flex flex-wrap items-baseline gap-x-3">
                <a href={`#strip-${v.scene_id}`} className="font-mono font-semibold text-red-800 underline dark:text-red-300">
                  {v.scene_id}
                </a>
                {v.day !== undefined ? <span className="text-slate-600 dark:text-slate-400">Day {v.day + 1}</span> : null}
                <span className="font-mono text-xs text-slate-600 dark:text-slate-400">{v.constraint_tag}</span>
              </p>
              <p>{v.message}</p>
            </li>
          ))}
        </ul>
      )}
    </section>
  );
}
