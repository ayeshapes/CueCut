import type { Metadata } from 'next';
import { ProductionView } from '@/components/production-view';

export const metadata: Metadata = { title: 'Production' };

export default function Page() {
  return (
    <section className="space-y-4">
      <h1 className="text-xl font-semibold">Production</h1>
      <ProductionView />
    </section>
  );
}
