import { act, render, screen } from '@testing-library/react';
import { beforeEach, describe, expect, it } from 'vitest';
import { markMock, resetMockFlag } from '@/api/mock-flag';
import { MockBadge } from './mock-badge';

beforeEach(() => resetMockFlag());

describe('MockBadge', () => {
  it('shows nothing until the API says mock', () => {
    render(<MockBadge />);
    expect(screen.queryByText('Mock data')).not.toBeInTheDocument();
  });

  it('appears, inside a status region, as soon as the API says mock', () => {
    render(<MockBadge />);
    act(() => markMock());
    expect(screen.getByRole('status')).toHaveTextContent('Mock data');
  });
});
