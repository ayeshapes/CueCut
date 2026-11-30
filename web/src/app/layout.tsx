import type { Metadata } from 'next';
import type { ReactNode } from 'react';
import { SideNav } from '@/components/side-nav';
import { TopBar } from '@/components/top-bar';
import './globals.css';

export const metadata: Metadata = {
  title: { default: 'CueCut', template: '%s · CueCut' },
  description: 'Production scheduling and optimization for film and TV.',
};

export default function RootLayout({ children }: { children: ReactNode }) {
  return (
    <html lang="en">
      <body className="flex h-dvh flex-col bg-white text-slate-900 antialiased md:flex-row dark:bg-slate-950 dark:text-slate-100">
        <SideNav />
        <div className="flex min-h-0 min-w-0 flex-1 flex-col">
          <TopBar />
          <main className="min-h-0 flex-1 overflow-auto p-6">{children}</main>
        </div>
      </body>
    </html>
  );
}
