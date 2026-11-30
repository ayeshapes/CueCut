import { chartGeometry, type ChartPoint } from '@/lib/run-chart';

const BOX = { width: 600, height: 220, left: 56, right: 16, top: 16, bottom: 40 } as const;

/**
 * Best penalty points over time, from the progress samples taken while polling.
 * Inline SVG, no chart library. Lower is better, so an improving run slopes down.
 */
export function CostChart({ points }: { points: readonly ChartPoint[] }) {
  if (points.length === 0) {
    return (
      <p className="rounded-lg border border-dashed border-slate-300 px-3 py-6 text-center text-sm text-slate-600 dark:border-slate-700 dark:text-slate-400">
        The line appears once the first valid schedule exists.
      </p>
    );
  }
  const g = chartGeometry(points, BOX);
  const first = g.dots[0]!;
  const last = g.dots[g.dots.length - 1]!;
  const summary = `Best penalty points over time: ${first.value} at ${Math.floor(first.ms / 1000)} seconds, ${last.value} at ${Math.floor(last.ms / 1000)} seconds, ${g.dots.length} samples.`;

  return (
    <figure className="m-0">
      <svg viewBox={`0 0 ${BOX.width} ${BOX.height}`} role="img" aria-label={summary} className="h-auto w-full max-w-2xl text-slate-700 dark:text-slate-300" data-testid="cost-chart">
        <title>{summary}</title>
        {/* axes */}
        <line x1={g.plot.x0} y1={g.plot.y0} x2={g.plot.x0} y2={g.plot.y1} stroke="currentColor" strokeWidth="1" />
        <line x1={g.plot.x0} y1={g.plot.y1} x2={g.plot.x1} y2={g.plot.y1} stroke="currentColor" strokeWidth="1" />
        {/* y range */}
        <text x={g.plot.x0 - 6} y={g.plot.y0 + 4} textAnchor="end" fontSize="12" fill="currentColor">{g.yMax}</text>
        {g.yMax !== g.yMin ? (
          <text x={g.plot.x0 - 6} y={g.plot.y1 + 4} textAnchor="end" fontSize="12" fill="currentColor">{g.yMin}</text>
        ) : null}
        {/* x range */}
        <text x={g.plot.x0} y={g.plot.y1 + 16} textAnchor="middle" fontSize="12" fill="currentColor">0</text>
        <text x={g.plot.x1} y={g.plot.y1 + 16} textAnchor="end" fontSize="12" fill="currentColor">{g.xMaxSeconds}</text>
        <text x={(g.plot.x0 + g.plot.x1) / 2} y={BOX.height - 6} textAnchor="middle" fontSize="12" fill="currentColor">Elapsed (seconds)</text>
        <text x={12} y={(g.plot.y0 + g.plot.y1) / 2} textAnchor="middle" fontSize="12" fill="currentColor" transform={`rotate(-90 12 ${(g.plot.y0 + g.plot.y1) / 2})`}>
          Penalty points
        </text>
        {/* the line */}
        <path d={g.path} fill="none" strokeWidth="2" strokeLinejoin="round" strokeLinecap="round" className="stroke-sky-700 dark:stroke-sky-300" data-testid="cost-line" />
        {g.dots.map((d) => (
          <circle key={d.ms} cx={d.x} cy={d.y} r="3" className="fill-sky-700 dark:fill-sky-300" data-testid="cost-dot">
            <title>{`${Math.floor(d.ms / 1000)} s: ${d.value} penalty points`}</title>
          </circle>
        ))}
      </svg>
    </figure>
  );
}
