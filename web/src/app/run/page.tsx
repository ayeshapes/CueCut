import type { Metadata } from 'next';
import { RunView } from '@/components/run-view';

export const metadata: Metadata = { title: 'Run' };

export default function Page() {
  return (
    <section className="space-y-4">
      <h1 className="text-xl font-semibold">Run</h1>
      <p className="text-sm text-slate-600 dark:text-slate-400">Start a scheduling job and follow its progress.</p>
      <RunView />
    </section>
  );
}
