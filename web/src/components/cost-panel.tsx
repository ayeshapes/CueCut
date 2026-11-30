import type { CostBreakdown } from '@/api';
import { formatMoney } from '@/lib/money';
import { sumMoney } from '@/lib/schedule-view';

const KIND_LABELS: Record<string, string> = {
  CAST_LABOR: 'Cast labor',
  CREW_LABOR: 'Crew labor',
  OVERTIME: 'Overtime',
  LOCATION_FEES: 'Location fees',
  EQUIPMENT: 'Equipment',
  TRAVEL: 'Travel',
  OTHER: 'Other',
};

const TH = 'px-3 py-2 text-xs font-semibold uppercase tracking-wide text-slate-600 dark:text-slate-400';

/**
 * Monetary cost and preference penalties, in separate sections: money is minor units
 * and is never added to penalty points. Every number shown is an integer from the API
 * (money through formatMoney); a component list that does not add up is reported, not hidden.
 */
export function CostPanel({ cost }: { cost: CostBreakdown | null | undefined }) {
  if (!cost) {
    return (
      <section aria-labelledby="cost-heading" className="rounded-lg border border-slate-200 dark:border-slate-800">
        <h2 id="cost-heading" className="bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">Cost</h2>
        <p className="px-3 py-3 text-sm text-slate-600 dark:text-slate-400">No cost model applies to this schedule.</p>
      </section>
    );
  }
  const { monetary, penalties } = cost;
  const moneySum = sumMoney(monetary.components.map((c) => c.amount));
  const moneyAgrees = moneySum !== null ? moneySum.amount_minor === monetary.total.amount_minor && moneySum.currency === monetary.total.currency : monetary.components.length === 0;
  let pointSum = 0;
  for (const p of penalties.components) pointSum += p.points;
  const pointsAgree = pointSum === penalties.total_points;

  return (
    <section aria-labelledby="cost-heading" className="space-y-4">
      <h2 id="cost-heading" className="text-sm font-semibold">Cost</h2>

      <div aria-labelledby="monetary-heading" role="group" className="overflow-hidden rounded-lg border border-slate-200 dark:border-slate-800">
        <h3 id="monetary-heading" className="bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">Monetary cost</h3>
        <table className="w-full text-left text-sm">
          <caption className="sr-only">Monetary cost by component</caption>
          <thead>
            <tr>
              <th scope="col" className={TH}>Component</th>
              <th scope="col" className={`${TH} text-right`}>Amount</th>
            </tr>
          </thead>
          <tbody className="divide-y divide-slate-200 dark:divide-slate-800">
            {monetary.components.map((c) => (
              <tr key={c.kind}>
                <th scope="row" className="px-3 py-2 font-normal">{KIND_LABELS[c.kind] ?? c.kind}</th>
                <td className="px-3 py-2 text-right tabular-nums" data-testid="money-component">{formatMoney(c.amount.amount_minor, c.amount.currency)}</td>
              </tr>
            ))}
          </tbody>
          <tfoot>
            <tr className="border-t border-slate-300 dark:border-slate-700">
              <th scope="row" className="px-3 py-2">Total</th>
              <td className="px-3 py-2 text-right font-semibold tabular-nums" data-testid="money-total">{formatMoney(monetary.total.amount_minor, monetary.total.currency)}</td>
            </tr>
          </tfoot>
        </table>
        {moneyAgrees ? null : (
          <p role="alert" className="border-t border-red-300 bg-red-50 px-3 py-2 text-sm text-red-900 dark:border-red-500/50 dark:bg-red-500/10 dark:text-red-200">
            The components add up to {moneySum ? formatMoney(moneySum.amount_minor, moneySum.currency) : 'a mixed or unreadable amount'}, not the reported total.
          </p>
        )}
      </div>

      <div aria-labelledby="penalty-heading" role="group" className="overflow-hidden rounded-lg border border-slate-200 dark:border-slate-800">
        <h3 id="penalty-heading" className="bg-slate-100 px-3 py-2 text-sm font-semibold dark:bg-slate-900">Preference penalties</h3>
        <p className="px-3 pt-2 text-xs text-slate-600 dark:text-slate-400">Unitless points from soft constraints. Not money, and not added to the cost above.</p>
        <table className="w-full text-left text-sm">
          <caption className="sr-only">Preference penalties by soft constraint</caption>
          <thead>
            <tr>
              <th scope="col" className={TH}>Constraint</th>
              <th scope="col" className={`${TH} text-right`}>Times</th>
              <th scope="col" className={`${TH} text-right`}>Points</th>
            </tr>
          </thead>
          <tbody className="divide-y divide-slate-200 dark:divide-slate-800">
            {penalties.components.map((p) => (
              <tr key={p.constraint_tag}>
                <th scope="row" className="px-3 py-2 font-mono font-normal">{p.constraint_tag}</th>
                <td className="px-3 py-2 text-right tabular-nums">{p.occurrences ?? ''}</td>
                <td className="px-3 py-2 text-right tabular-nums" data-testid="penalty-component">{p.points}</td>
              </tr>
            ))}
          </tbody>
          <tfoot>
            <tr className="border-t border-slate-300 dark:border-slate-700">
              <th scope="row" className="px-3 py-2" colSpan={2}>Total points</th>
              <td className="px-3 py-2 text-right font-semibold tabular-nums" data-testid="penalty-total">{penalties.total_points}</td>
            </tr>
          </tfoot>
        </table>
        {pointsAgree ? null : (
          <p role="alert" className="border-t border-red-300 bg-red-50 px-3 py-2 text-sm text-red-900 dark:border-red-500/50 dark:bg-red-500/10 dark:text-red-200">
            The components add up to {pointSum} points, not the reported total.
          </p>
        )}
      </div>
    </section>
  );
}
