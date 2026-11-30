'use client';

import { useEffect, useState } from 'react';
import type { Instance, Schedule } from '@/api';
import { api } from '@/api/client';
import { loadViolationSample } from './dev-sample';
import { ScheduleResults } from './schedule-results';

type State =
  | { status: 'loading' }
  | { status: 'error'; message: string }
  | { status: 'ready'; instance: Instance; schedule: Schedule };

type Source = 'committed' | 'violation-sample';

/** Visible in `next dev` and tests; compiled out of a production build. */
const DEV_SWITCH = process.env.NODE_ENV !== 'production';

/**
 * Loads GET /instance and GET /schedule and shows them as board, day and calendar views.
 * Without `jobId` that is the committed schedule; with it, the schedule that job produced.
 * Remount (key) when `jobId` changes.
 */
export function ResultsView({ jobId }: { jobId?: string } = {}) {
  const [state, setState] = useState<State>({ status: 'loading' });
  const [source, setSource] = useState<Source>('committed');
  const [sample, setSample] = useState<{ schedule: Schedule } | { error: string } | null>(null);

  useEffect(() => {
    const controller = new AbortController();
    const { signal } = controller;
    Promise.all([api.GET('/instance', { signal }), api.GET('/schedule', { params: { query: jobId ? { job_id: jobId } : {} }, signal })])
      .then(([inst, sched]) => {
        if (signal.aborted) return;
        const failed = inst.error ?? sched.error;
        if (failed) setState({ status: 'error', message: `${failed.error.code}: ${failed.error.message}` });
        else if (inst.data && sched.data) setState({ status: 'ready', instance: inst.data, schedule: sched.data });
        else setState({ status: 'error', message: 'Empty response.' });
      })
      .catch((e: unknown) => {
        if (signal.aborted) return;
        setState({ status: 'error', message: e instanceof Error ? `Could not reach the API (${e.message}).` : 'Could not reach the API.' });
      });
    return () => controller.abort();
  }, [jobId]);

  useEffect(() => {
    if (!DEV_SWITCH || source !== 'violation-sample' || sample) return;
    let cancelled = false;
    loadViolationSample().then(
      (schedule) => {
        if (!cancelled) setSample({ schedule });
      },
      (e: unknown) => {
        if (!cancelled) setSample({ error: e instanceof Error ? e.message : 'Could not load the sample.' });
      },
    );
    return () => {
      cancelled = true;
    };
  }, [source, sample]);

  if (state.status === 'loading') {
    return (
      <p role="status" className="text-sm text-slate-600 dark:text-slate-400">
        Loading schedule…
      </p>
    );
  }
  if (state.status === 'error') {
    return (
      <p role="alert" className="rounded-md border border-red-300 bg-red-50 px-3 py-2 text-sm text-red-900 dark:border-red-500/50 dark:bg-red-500/10 dark:text-red-200">
        Could not load the schedule: {state.message}
      </p>
    );
  }

  const { instance } = state;
  const showSample = DEV_SWITCH && source === 'violation-sample';
  const sampleReady = sample && 'schedule' in sample ? sample.schedule : null;
  const schedule = showSample && sampleReady ? sampleReady : state.schedule;

  return (
    <div className="space-y-3">
      {DEV_SWITCH ? (
        <div className="flex flex-wrap items-center gap-2 rounded-md border border-dashed border-slate-400 px-3 py-2 text-sm dark:border-slate-600">
          <label htmlFor="schedule-source" className="font-medium">Schedule source (dev only)</label>
          <select
            id="schedule-source"
            value={source}
            onChange={(e) => setSource(e.target.value === 'violation-sample' ? 'violation-sample' : 'committed')}
            className="rounded border border-slate-300 bg-white px-2 py-1 dark:border-slate-600 dark:bg-slate-900"
          >
            <option value="committed">Committed schedule (API)</option>
            <option value="violation-sample">Sample with a violation</option>
          </select>
          {showSample && !sample ? <span role="status">Loading sample…</span> : null}
          {showSample && sample && 'error' in sample ? <span role="alert">{sample.error}</span> : null}
        </div>
      ) : null}
      <p className="text-sm text-slate-600 dark:text-slate-400">
        {schedule.total_scenes} scenes over {schedule.day_count} days
        {jobId ? ` · from job ${jobId}` : ''}
      </p>
      <ScheduleResults instance={instance} schedule={schedule} />
    </div>
  );
}
