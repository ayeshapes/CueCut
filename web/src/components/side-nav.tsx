'use client';

import Link from 'next/link';
import { usePathname } from 'next/navigation';

export const NAV_ITEMS = [
  { href: '/production', label: 'Production' },
  { href: '/run', label: 'Run' },
  { href: '/results', label: 'Results' },
] as const;

export function SideNav() {
  const pathname = usePathname();
  return (
    <aside className="flex shrink-0 flex-col border-b border-slate-200 bg-slate-50 md:w-56 md:border-r md:border-b-0 dark:border-slate-800 dark:bg-slate-900">
      <div className="flex h-14 items-center px-6 text-base font-bold tracking-tight">CueCut</div>
      <nav aria-label="Main" className="flex gap-1 px-3 pb-3 md:flex-col md:pb-0">
        {NAV_ITEMS.map(({ href, label }) => {
          const active = pathname === href || pathname.startsWith(`${href}/`);
          return (
            <Link
              key={href}
              href={href}
              aria-current={active ? 'page' : undefined}
              className={
                'rounded-md px-3 py-2 text-sm font-medium transition-colors ' +
                (active
                  ? 'bg-slate-900 text-white dark:bg-slate-100 dark:text-slate-900'
                  : 'text-slate-700 hover:bg-slate-200 dark:text-slate-300 dark:hover:bg-slate-800')
              }
            >
              {label}
            </Link>
          );
        })}
      </nav>
    </aside>
  );
}
