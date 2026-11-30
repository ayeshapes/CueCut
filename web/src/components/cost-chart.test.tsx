import { render, screen } from '@testing-library/react';
import { describe, expect, it } from 'vitest';
import { CostChart } from './cost-chart';

describe('CostChart', () => {
  it('says when there is nothing to draw yet', () => {
    render(<CostChart points={[]} />);
    expect(screen.getByText(/first valid schedule/)).toBeInTheDocument();
    expect(screen.queryByTestId('cost-chart')).toBeNull();
  });

  it('draws one line and one dot per sample as inline SVG, with a text summary', () => {
    render(
      <CostChart
        points={[
          { ms: 2000, value: 4000 },
          { ms: 3000, value: 3500 },
          { ms: 4000, value: 3000 },
        ]}
      />,
    );
    const svg = screen.getByRole('img');
    expect(svg.tagName.toLowerCase()).toBe('svg');
    expect(svg).toHaveAccessibleName(/4000 at 2 seconds, 3000 at 4 seconds, 3 samples/);
    expect(screen.getAllByTestId('cost-dot')).toHaveLength(3);
    expect(screen.getByTestId('cost-line').getAttribute('d')).toMatch(/^M\d+ \d+ L\d+ \d+ L\d+ \d+$/);
    expect(screen.getByText('Elapsed (seconds)')).toBeInTheDocument();
    expect(screen.getByText('Penalty points')).toBeInTheDocument();
  });
});
