'use client';

import { useEffect } from 'react';
import { api } from '@/api/client';
import { MockBadge } from './mock-badge';

// The API has no project name in v0 (a single instance, no metadata), so it comes from configuration.
const PROJECT_NAME = process.env.NEXT_PUBLIC_PROJECT_NAME?.trim() || 'Untitled project';

export function TopBar() {
  // One cheap request on first load so the badge is right on every page, not
  // only after a screen has made a request. The client's middleware does the
  // detecting; the result itself is not needed here. Failure is fine: no
  // answer means no badge.
  useEffect(() => {
    const controller = new AbortController();
    api.GET('/profiles', { signal: controller.signal }).catch(() => {});
    return () => controller.abort();
  }, []);

  return (
    <header className="flex h-14 shrink-0 items-center justify-between gap-4 border-b border-slate-200 bg-white px-6 dark:border-slate-800 dark:bg-slate-950">
      <div className="min-w-0">
        <p className="text-[11px] font-medium uppercase tracking-wider text-slate-500 dark:text-slate-400">Project</p>
        <p className="truncate text-sm font-semibold leading-tight">{PROJECT_NAME}</p>
      </div>
      <MockBadge />
    </header>
  );
}
