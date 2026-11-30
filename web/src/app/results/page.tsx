import type { Metadata } from 'next';
import { ResultsView } from '@/components/results-view';

export const metadata: Metadata = { title: 'Results' };

export default async function Page({ searchParams }: { searchParams: Promise<Record<string, string | string[] | undefined>> }) {
  const { job_id } = await searchParams;
  // Passed on as given; the API rejects a malformed id and the view shows its message.
  const jobId = typeof job_id === 'string' && job_id !== '' ? job_id : undefined;
  return (
    <section className="space-y-4">
      <h1 className="text-xl font-semibold">Results</h1>
      <ResultsView key={jobId ?? 'committed'} {...(jobId ? { jobId } : {})} />
    </section>
  );
}
