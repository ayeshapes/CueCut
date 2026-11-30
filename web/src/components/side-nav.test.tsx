import { render, screen } from '@testing-library/react';
import { describe, expect, it, vi } from 'vitest';
import { SideNav } from './side-nav';

const pathname = vi.fn<() => string>();
vi.mock('next/navigation', () => ({ usePathname: () => pathname() }));

describe('SideNav', () => {
  it('lists Production, Run and Results in order, linking to their routes', () => {
    pathname.mockReturnValue('/production');
    render(<SideNav />);
    const links = screen.getAllByRole('link');
    expect(links.map((a) => [a.textContent, a.getAttribute('href')])).toEqual([
      ['Production', '/production'],
      ['Run', '/run'],
      ['Results', '/results'],
    ]);
  });

  it.each([
    ['/production', 'Production'],
    ['/run', 'Run'],
    ['/results', 'Results'],
    ['/results/job-0001', 'Results'],
  ])('marks only the current section on %s', (path, current) => {
    pathname.mockReturnValue(path);
    render(<SideNav />);
    const marked = screen.getAllByRole('link').filter((a) => a.getAttribute('aria-current') === 'page');
    expect(marked.map((a) => a.textContent)).toEqual([current]);
  });
});
