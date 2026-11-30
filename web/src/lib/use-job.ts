'use client';

import { useCallback, useEffect, useRef, useState } from 'react';
import type { Job, JobStatus } from '@/api';
import { api } from '@/api/client';
import type { ChartPoint } from '@/lib/run-chart';

export const POLL_MS = 1000;
export const MAX_POLL_FAILURES = 3;

const FINAL: readonly JobStatus[] = ['succeeded', 'failed', 'cancelled'];
export const isFinal = (s: JobStatus) => FINAL.includes(s);

/** One progress reply, with the time it arrived (ms since Start). */
export interface Sample {
  ms: number;
  penalty: number | null;
}

export interface Run {
  job: Job;
  elapsedMs: number;
  samples: Sample[];
  stoppedAtLimit: boolean;
}

export interface StartInput {
  profileId: string;
  /** Decimal digits; the API's Seed, never a JS number. */
  seed: string;
  limitSeconds: number;
}

const describeError = (e: unknown) => (e instanceof Error ? e.message : 'Unknown error.');

/**
 * Starts one scheduling job and follows it: POST /jobs, then GET /jobs/{id} once a second until
 * the job is final. Each reply with progress is one sample for the cost chart.
 *
 * Polling stops when the job is final, after three failed polls in a row, and when the component
 * using the hook unmounts (the pending request is aborted and the timer cleared).
 *
 * The API has no time-limit field, so the limit is enforced here: the first poll at or past it
 * asks for a cancel, once.
 */
export function useJob() {
  const [starting, setStarting] = useState(false);
  const [startError, setStartError] = useState<string | null>(null);
  const [run, setRun] = useState<Run | null>(null);
  const [pollError, setPollError] = useState<string | null>(null);
  const [cancelError, setCancelError] = useState<string | null>(null);

  // What the polling loop needs without re-creating it on every render.
  const startedAtRef = useRef(0);
  const limitMsRef = useRef(0);
  const limitStopSentRef = useRef(false);

  const requestCancel = useCallback(async (id: string) => {
    setCancelError(null);
    try {
      const { data, error } = await api.POST('/jobs/{id}/cancel', { params: { path: { id } } });
      if (error) throw new Error(`${error.error.code}: ${error.error.message}`);
      if (!data) throw new Error('Empty response.');
      const elapsedMs = Date.now() - startedAtRef.current;
      setRun((prev) => (prev && prev.job.id === data.id ? { ...prev, job: data, elapsedMs } : prev));
    } catch (e) {
      setCancelError(`Could not cancel: ${describeError(e)}`);
    }
  }, []);

  const jobId = run?.job.id;
  const active = run ? !isFinal(run.job.status) : false;

  useEffect(() => {
    if (!jobId || !active) return;
    const controller = new AbortController();
    let timer: ReturnType<typeof setTimeout> | undefined;
    let failures = 0;

    const tick = async () => {
      try {
        const { data, error } = await api.GET('/jobs/{id}', { params: { path: { id: jobId } }, signal: controller.signal });
        if (controller.signal.aborted) return;
        if (error) throw new Error(`${error.error.code}: ${error.error.message}`);
        if (!data) throw new Error('Empty response.');
        failures = 0;
        setPollError(null);
        const elapsedMs = Date.now() - startedAtRef.current;
        const penalty = data.progress?.best_penalty_points ?? null;
        setRun((prev) =>
          prev && prev.job.id === data.id
            ? { ...prev, job: data, elapsedMs, samples: data.progress ? [...prev.samples, { ms: elapsedMs, penalty }] : prev.samples }
            : prev,
        );
        if (isFinal(data.status)) return;
        if (!data.cancel_requested && !limitStopSentRef.current && elapsedMs >= limitMsRef.current) {
          limitStopSentRef.current = true;
          setRun((prev) => (prev ? { ...prev, stoppedAtLimit: true } : prev));
          await requestCancel(jobId);
          if (controller.signal.aborted) return;
        }
      } catch (e) {
        if (controller.signal.aborted) return;
        failures += 1;
        setPollError(`Could not read job status (${describeError(e)}).${failures >= MAX_POLL_FAILURES ? ' Gave up after 3 tries.' : ' Retrying.'}`);
        if (failures >= MAX_POLL_FAILURES) return;
      }
      timer = setTimeout(tick, POLL_MS);
    };

    timer = setTimeout(tick, POLL_MS);
    return () => {
      controller.abort();
      if (timer !== undefined) clearTimeout(timer);
    };
  }, [jobId, active, requestCancel]);

  const start = useCallback(async ({ profileId, seed, limitSeconds }: StartInput) => {
    setStarting(true);
    setStartError(null);
    setPollError(null);
    setCancelError(null);
    try {
      const { data, error } = await api.POST('/jobs', { body: { profile_id: profileId, seed } });
      if (error) throw new Error(`${error.error.code}: ${error.error.message}`);
      if (!data) throw new Error('Empty response.');
      startedAtRef.current = Date.now();
      limitMsRef.current = limitSeconds * 1000;
      limitStopSentRef.current = false;
      setRun({ job: data, elapsedMs: 0, samples: [], stoppedAtLimit: false });
    } catch (e) {
      setStartError(`Could not start the job: ${describeError(e)}`);
    } finally {
      setStarting(false);
    }
  }, []);

  const cancel = useCallback(async () => {
    if (jobId) await requestCancel(jobId);
  }, [jobId, requestCancel]);

  /** Samples that carry a cost, in arrival order. */
  const points: ChartPoint[] = (run?.samples ?? []).flatMap((s) => (s.penalty === null ? [] : [{ ms: s.ms, value: s.penalty }]));

  return { run, active, starting, startError, pollError, cancelError, points, start, cancel };
}
