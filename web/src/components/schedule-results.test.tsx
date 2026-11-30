import { fireEvent, render, screen, within } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import type { Instance, Schedule } from '@/api';
import instanceJson from '../../mock/data/sample-instance.json';
import validJson from '../../mock/data/sample-schedule.json';
import violationJson from '../../mock/data/sample-schedule-with-violation.json';
import { ScheduleResults } from './schedule-results';

const instance = instanceJson as unknown as Instance;
const valid = validJson as unknown as Schedule;
const withViolation = violationJson as unknown as Schedule;

describe('violation panel', () => {
  it('lists the violation with its message and the right scene, and outlines only that strip', () => {
    render(<ScheduleResults instance={instance} schedule={withViolation} />);
    const items = screen.getAllByTestId('violation');
    expect(items).toHaveLength(withViolation.violations.length);
    const v = withViolation.violations[0]!;
    expect(v.scene_id).toBe('S11');
    expect(items[0]).toHaveAttribute('data-scene', 'S11');
    expect(within(items[0]!).getByText('S11')).toBeInTheDocument();
    expect(items[0]).toHaveTextContent(v.message);
    expect(screen.getByRole('heading', { name: 'Violations (1)' })).toBeInTheDocument();

    const flagged = screen.getAllByTestId('strip').filter((s) => s.hasAttribute('data-violation'));
    expect(flagged.map((s) => s.getAttribute('data-scene'))).toEqual(['S11']);
    expect(within(flagged[0]!).getByText(/Violation/)).toBeInTheDocument(); // in words, not colour alone
  });

  it('is empty, and flags no strip, for a valid schedule', () => {
    render(<ScheduleResults instance={instance} schedule={valid} />);
    expect(screen.getByText(/No violations/)).toBeInTheDocument();
    expect(screen.queryAllByTestId('violation')).toHaveLength(0);
    expect(screen.getAllByTestId('strip').some((s) => s.hasAttribute('data-violation'))).toBe(false);
  });
});

describe('day view', () => {
  it('opens from a day header and lists scenes in time order with the gap after them', () => {
    render(<ScheduleResults instance={instance} schedule={valid} />);
    fireEvent.click(screen.getByRole('button', { name: 'Day 2' }));
    expect(screen.getByRole('heading', { name: /Day 2.*Tue 8 Dec 2026/ })).toBeInTheDocument();
    expect(screen.getAllByTestId('strip').map((s) => s.getAttribute('data-scene'))).toEqual(['S01', 'S02', 'S09']);
    const gaps = screen.getAllByTestId('gap');
    expect(gaps).toHaveLength(1);
    expect(gaps[0]).toHaveTextContent('13:00 to 18:00');
    expect(gaps[0]).toHaveTextContent('5 h');
  });

  it('switches day with the day buttons', () => {
    render(<ScheduleResults instance={instance} schedule={valid} />);
    fireEvent.click(screen.getByRole('button', { name: 'Day' }));
    expect(screen.getByRole('heading', { name: /Day 1.*Mon 7 Dec 2026/ })).toBeInTheDocument();
    fireEvent.click(screen.getByRole('button', { name: 'Day 4' }));
    expect(screen.getAllByTestId('strip').map((s) => s.getAttribute('data-scene'))).toEqual(['S07']);
  });
});

describe('calendar view', () => {
  it('marks each shooting day in a December 2026 grid, and opens the day on click', () => {
    render(<ScheduleResults instance={instance} schedule={valid} />);
    fireEvent.click(screen.getByRole('button', { name: 'Calendar' }));
    expect(screen.getByRole('table', { name: 'December 2026' })).toBeInTheDocument();
    const shoots = screen.getAllByTestId('shoot-day');
    expect(shoots).toHaveLength(valid.days.filter((d) => d.entries.length > 0).length);
    expect(shoots[0]).toHaveTextContent('7');
    expect(shoots[0]).toHaveTextContent('Day 1');
    expect(shoots[0]).toHaveTextContent('3 scenes');
    fireEvent.click(within(shoots[2]!).getByRole('button'));
    expect(screen.getByRole('heading', { name: /Day 3.*Wed 9 Dec 2026/ })).toBeInTheDocument();
  });

  it('shows a violation marker on the day it falls on', () => {
    render(<ScheduleResults instance={instance} schedule={withViolation} />);
    fireEvent.click(screen.getByRole('button', { name: 'Calendar' }));
    const marked = screen.getAllByTestId('shoot-day').filter((c) => c.textContent?.includes('Violation'));
    expect(marked).toHaveLength(1);
    expect(marked[0]).toHaveTextContent('Day 4');
  });
});
