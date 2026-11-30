'use client';

import { useEffect, useState } from 'react';
import type { Instance } from '@/api';
import { api } from '@/api/client';
import { SceneTable } from './scene-table';

type State =
  | { status: 'loading' }
  | { status: 'error'; message: string }
  | { status: 'ready'; instance: Instance };

/** Loads GET /instance and lists its scenes. */
export function ProductionView() {
  const [state, setState] = useState<State>({ status: 'loading' });

  useEffect(() => {
    const controller = new AbortController();
    api
      .GET('/instance', { signal: controller.signal })
      .then(({ data, error }) => {
        if (controller.signal.aborted) return;
        if (data) setState({ status: 'ready', instance: data });
        else setState({ status: 'error', message: error ? `${error.error.code}: ${error.error.message}` : 'Empty response.' });
      })
      .catch((e: unknown) => {
        if (controller.signal.aborted) return;
        setState({ status: 'error', message: e instanceof Error ? `Could not reach the API (${e.message}).` : 'Could not reach the API.' });
      });
    return () => controller.abort();
  }, []);

  if (state.status === 'loading') {
    return (
      <p role="status" className="text-sm text-slate-600 dark:text-slate-400">
        Loading production…
      </p>
    );
  }
  if (state.status === 'error') {
    return (
      <p role="alert" className="rounded-md border border-red-300 bg-red-50 px-3 py-2 text-sm text-red-900 dark:border-red-500/50 dark:bg-red-500/10 dark:text-red-200">
        Could not load the production: {state.message}
      </p>
    );
  }

  const { instance } = state;
  return (
    <div className="space-y-3">
      <p className="text-sm text-slate-600 dark:text-slate-400">
        {instance.scenes.length} scenes over {instance.day_count} days
      </p>
      <SceneTable scenes={instance.scenes} locations={instance.locations} actors={instance.actors} />
    </div>
  );
}
