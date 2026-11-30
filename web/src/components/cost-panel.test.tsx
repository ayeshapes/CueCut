import { render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { Schedule } from '@/api';
import scheduleJson from '../../mock/data/sample-schedule.json';
import { formatMoney } from '@/lib/money';
import { CostPanel } from './cost-panel';

const schedule = scheduleJson as unknown as Schedule;
const cost = schedule.cost!;

describe('CostPanel', () => {
  it('shows the JSON totals, as text built from the integers', () => {
    render(<CostPanel cost={cost} />);
    expect(screen.getByTestId('money-total')).toHaveTextContent(formatMoney(cost.monetary.total.amount_minor, cost.monetary.total.currency));
    expect(screen.getByTestId('money-total')).toHaveTextContent('$52,950.00');
    expect(screen.getByTestId('penalty-total')).toHaveTextContent(String(cost.penalties.total_points));
    expect(screen.getByTestId('penalty-total').textContent).toBe('1800');
  });

  it('shows every component, and the components add up to the totals shown', () => {
    render(<CostPanel cost={cost} />);
    expect(screen.getAllByTestId('money-component').map((c) => c.textContent)).toEqual(
      cost.monetary.components.map((c) => formatMoney(c.amount.amount_minor, c.amount.currency)),
    );
    expect(screen.getAllByTestId('penalty-component').map((c) => c.textContent)).toEqual(cost.penalties.components.map((c) => String(c.points)));
    expect(cost.monetary.components.reduce((n, c) => n + c.amount.amount_minor, 0)).toBe(cost.monetary.total.amount_minor);
    expect(cost.penalties.components.reduce((n, c) => n + c.points, 0)).toBe(cost.penalties.total_points);
    expect(screen.queryByRole('alert')).toBeNull();
  });

  it('keeps money and penalties in separate sections', () => {
    render(<CostPanel cost={cost} />);
    const money = screen.getByRole('group', { name: 'Monetary cost' });
    const penalties = screen.getByRole('group', { name: 'Preference penalties' });
    expect(within(money).queryByText('actor-idle')).toBeNull();
    expect(within(money).getByText('Cast labor')).toBeInTheDocument();
    expect(within(penalties).getByText('actor-idle')).toBeInTheDocument();
    expect(within(penalties).queryByText(/\$/)).toBeNull();
  });

  it('reports components that do not add up to the total instead of hiding it', () => {
    const bad = { ...cost, monetary: { ...cost.monetary, total: { amount_minor: cost.monetary.total.amount_minor + 1, currency: 'USD' } } };
    render(<CostPanel cost={bad} />);
    expect(screen.getByRole('alert')).toHaveTextContent('$52,950.00');
  });

  it('says so when there is no cost model', () => {
    render(<CostPanel cost={null} />);
    expect(screen.getByText('No cost model applies to this schedule.')).toBeInTheDocument();
  });
});
