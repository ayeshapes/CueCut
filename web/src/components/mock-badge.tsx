'use client';

import { useIsMock } from '@/api/mock-flag';

/** "Mock data" pill, rendered only when the API has said it is the mock server. The wrapper is always present so screen readers get the change announced. */
export function MockBadge() {
  const isMock = useIsMock();
  return (
    <span role="status">
      {isMock ? (
        <span
          title="Responses come from the mock server, not the scheduling engine."
          className="inline-flex items-center gap-1.5 rounded-full border border-amber-400 bg-amber-100 px-2.5 py-0.5 text-xs font-semibold text-amber-900 dark:border-amber-500/60 dark:bg-amber-500/15 dark:text-amber-200"
        >
          <span aria-hidden className="size-1.5 rounded-full bg-amber-500" />
          Mock data
        </span>
      ) : null}
    </span>
  );
}
