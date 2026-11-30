'use client';

import Link from 'next/link';
import { useCallback, useEffect, useState } from 'react';
import type { Job, JobStatus, Profile } from '@/api';
import { api } from '@/api/client';
import { formatElapsed } from '@/lib/run-chart';
import { MAX_SEED, parseSeed, randomSeed } from '@/lib/seed';
import { isFinal, useJob } from '@/lib/use-job';
import { CostChart } from './cost-chart';

const MAX_LIMIT_SECONDS = 3600;
const DEFAULT_LIMIT_SECONDS = '30';

const STATUS_LABELS: Record<JobStatus, string> = {
  queued: 'Queued',
  running: 'Running',
  succeeded: 'Succeeded',
  failed: 'Failed',
  cancelled: 'Cancelled',
};
const PHASE_LABELS: Record<NonNullable<Job['progress']>['phase'], string> = {
  LOADING: 'Loading',
  CONSTRUCTING: 'Constructing',
  IMPROVING: 'Improving',
  VALIDATING: 'Validating',
};

/** Whole seconds, 1..3600, as typed; null when it is anything else. */
export function parseLimitSeconds(text: string): number | null {
  const t = text.trim();
  if (!/^[1-9][0-9]{0,3}$/.test(t)) return null;
  const n = Number(t);
  return n <= MAX_LIMIT_SECONDS ? n : null;
}

type ProfilesState = { status: 'loading' } | { status: 'error'; message: string } | { status: 'ready'; profiles: Profile[] };

const describeError = (e: unknown) => (e instanceof Error ? e.message : 'Unknown error.');

/**
 * Why a job ended without a schedule. The API sets `error` (its usual error envelope) when a job
 * fails, and leaves it null when a job is cancelled, so a cancelled job without one gets a plain
 * line instead.
 */
function JobOutcome({ job }: { job: Job }) {
  if (job.error) {
    return (
      <p role="alert" className="text-sm text-red-800 dark:text-red-300" data-testid="job-outcome">
        {job.error.code}: {job.error.message}
      </p>
    );
  }
  if (job.status === 'cancelled') {
    return (
      <p role="status" className="text-sm" data-testid="job-outcome">
        The job was cancelled. No schedule was produced.
      </p>
    );
  }
  return (
    <p role="alert" className="text-sm text-red-800 dark:text-red-300" data-testid="job-outcome">
      The job failed and the API gave no reason.
    </p>
  );
}

export function RunView({ makeSeed = randomSeed }: { makeSeed?: () => string } = {}) {
  const [profiles, setProfiles] = useState<ProfilesState>({ status: 'loading' });
  const [profileId, setProfileId] = useState('');
  const [limitText, setLimitText] = useState(DEFAULT_LIMIT_SECONDS);
  const [seedText, setSeedText] = useState('');
  const [chosenSeed, setChosenSeed] = useState<string | null>(null);

  const { run, active, starting, startError, pollError, cancelError, points, start: startJob, cancel } = useJob();

  const loadProfiles = useCallback((signal?: AbortSignal) => {
    api
      .GET('/profiles', signal ? { signal } : {})
      .then(({ data, error }) => {
        if (signal?.aborted) return;
        if (error) setProfiles({ status: 'error', message: `${error.error.code}: ${error.error.message}` });
        else if (data) {
          setProfiles({ status: 'ready', profiles: data.items });
          setProfileId((current) => (data.items.some((p) => p.id === current) ? current : (data.items[0]?.id ?? '')));
        } else setProfiles({ status: 'error', message: 'Empty response.' });
      })
      .catch((e: unknown) => {
        if (!signal?.aborted) setProfiles({ status: 'error', message: `Could not reach the API (${describeError(e)}).` });
      });
  }, []);

  useEffect(() => {
    const controller = new AbortController();
    loadProfiles(controller.signal);
    return () => controller.abort();
  }, [loadProfiles]);

  const seed = parseSeed(seedText);
  const limitSeconds = parseLimitSeconds(limitText);
  const canStart = !active && !starting && profiles.status === 'ready' && profileId !== '' && seed !== null && limitSeconds !== null;

  const start = () => {
    if (!canStart || seed === null || limitSeconds === null) return;
    void startJob({ profileId, seed, limitSeconds });
  };

  const chooseRandom = () => {
    const s = makeSeed();
    setSeedText(s);
    setChosenSeed(s);
  };

  const selected = profiles.status === 'ready' ? profiles.profiles.find((p) => p.id === profileId) : undefined;
  const seedInvalid = seedText.trim() !== '' && seed === null;
  const limitInvalid = limitSeconds === null;
  const inputClass = 'rounded border border-slate-300 bg-white px-2 py-1.5 text-sm disabled:opacity-60 dark:border-slate-600 dark:bg-slate-900';
  const buttonClass = 'rounded-md border border-slate-300 px-3 py-1.5 text-sm font-medium disabled:cursor-not-allowed disabled:opacity-50 dark:border-slate-600';

  return (
    <div className="grid gap-6 lg:grid-cols-[22rem_1fr]">
      <section aria-labelledby="run-setup" className="space-y-4">
        <h2 id="run-setup" className="text-sm font-semibold">Setup</h2>

        {profiles.status === 'loading' ? (
          <p role="status" className="text-sm text-slate-600 dark:text-slate-400">Loading profiles…</p>
        ) : profiles.status === 'error' ? (
          <div role="alert" className="space-y-2 rounded-md border border-red-300 bg-red-50 px-3 py-2 text-sm text-red-900 dark:border-red-500/50 dark:bg-red-500/10 dark:text-red-200">
            <p>Could not load profiles: {profiles.message}</p>
            <button type="button" className={buttonClass} onClick={() => {
              setProfiles({ status: 'loading' });
              loadProfiles();
            }}>Try again</button>
          </div>
        ) : (
          <div className="space-y-1">
            <label htmlFor="run-profile" className="block text-sm font-medium">Profile</label>
            <select id="run-profile" value={profileId} onChange={(e) => setProfileId(e.target.value)} disabled={active || starting} className={`${inputClass} w-full`}>
              {profiles.profiles.map((p) => (
                <option key={p.id} value={p.id}>{p.name}</option>
              ))}
            </select>
            {selected?.description ? <p className="text-xs text-slate-600 dark:text-slate-400">{selected.description}</p> : null}
          </div>
        )}

        <div className="space-y-1">
          <label htmlFor="run-limit" className="block text-sm font-medium">Time limit (seconds)</label>
          <input id="run-limit" type="text" inputMode="numeric" value={limitText} onChange={(e) => setLimitText(e.target.value)} disabled={active || starting} aria-invalid={limitInvalid} aria-describedby="run-limit-help" className={`${inputClass} w-28`} />
          <p id="run-limit-help" className={`text-xs ${limitInvalid ? 'text-red-800 dark:text-red-300' : 'text-slate-600 dark:text-slate-400'}`}>
            {limitInvalid
              ? `Enter a whole number from 1 to ${MAX_LIMIT_SECONDS}.`
              : 'Applied by this page, not sent to the server: the job is cancelled when the limit passes.'}
          </p>
        </div>

        <div className="space-y-1">
          <label htmlFor="run-seed" className="block text-sm font-medium">Seed</label>
          <div className="flex gap-2">
            <input
              id="run-seed"
              type="text"
              inputMode="numeric"
              autoComplete="off"
              value={seedText}
              onChange={(e) => {
                setSeedText(e.target.value);
                setChosenSeed(null);
              }}
              disabled={active || starting}
              aria-invalid={seedInvalid}
              aria-describedby="run-seed-help"
              className={`${inputClass} min-w-0 flex-1 font-mono`}
            />
            <button type="button" className={buttonClass} onClick={chooseRandom} disabled={active || starting}>Random</button>
          </div>
          <p id="run-seed-help" className={`text-xs ${seedInvalid ? 'text-red-800 dark:text-red-300' : 'text-slate-600 dark:text-slate-400'}`}>
            {seedInvalid
              ? `A whole number from 0 to ${MAX_SEED.toString()}, no sign and no leading zeros.`
              : seedText.trim() === ''
                ? `A whole number from 0 to ${MAX_SEED.toString()}, or press Random. The same seed gives the same schedule.`
                : 'The same seed gives the same schedule.'}
          </p>
          {chosenSeed !== null ? (
            <p role="status" className="text-xs">
              Random seed chosen: <span className="font-mono font-semibold">{chosenSeed}</span>
            </p>
          ) : null}
        </div>

        <div className="flex gap-2">
          <button type="button" onClick={start} disabled={!canStart} className="rounded-md border border-slate-900 bg-slate-900 px-4 py-1.5 text-sm font-medium text-white disabled:cursor-not-allowed disabled:opacity-50 dark:border-slate-100 dark:bg-slate-100 dark:text-slate-900">
            {starting ? 'Starting…' : 'Start'}
          </button>
          <button type="button" onClick={() => void cancel()} disabled={!run || !active || run.job.cancel_requested} className={buttonClass}>
            {run?.job.cancel_requested && active ? 'Cancelling…' : 'Cancel'}
          </button>
        </div>
        {startError ? <p role="alert" className="text-sm text-red-800 dark:text-red-300">{startError}</p> : null}
        {cancelError ? <p role="alert" className="text-sm text-red-800 dark:text-red-300">{cancelError}</p> : null}
      </section>

      <section aria-labelledby="run-progress" className="space-y-4">
        <h2 id="run-progress" className="text-sm font-semibold">Progress</h2>
        {!run ? (
          <p className="text-sm text-slate-600 dark:text-slate-400">No job yet. Choose a profile and a seed, then press Start.</p>
        ) : (
          <>
            <dl className="grid grid-cols-[max-content_1fr] gap-x-6 gap-y-1 text-sm" data-testid="job-facts">
              <dt className="text-slate-600 dark:text-slate-400">Job</dt>
              <dd className="font-mono">{run.job.id}</dd>
              <dt className="text-slate-600 dark:text-slate-400">Seed</dt>
              <dd className="font-mono">{run.job.seed}</dd>
              <dt className="text-slate-600 dark:text-slate-400">Status</dt>
              <dd data-testid="job-status" className="font-semibold">
                {STATUS_LABELS[run.job.status]}
                {run.job.progress && !isFinal(run.job.status) ? <span className="font-normal"> · {PHASE_LABELS[run.job.progress.phase]}</span> : null}
              </dd>
              <dt className="text-slate-600 dark:text-slate-400">Elapsed</dt>
              <dd data-testid="job-elapsed" className="tabular-nums">{formatElapsed(run.elapsedMs)}</dd>
              <dt className="text-slate-600 dark:text-slate-400">Iterations</dt>
              <dd data-testid="job-iterations" className="tabular-nums">{run.job.progress?.iterations ?? '—'}</dd>
              <dt className="text-slate-600 dark:text-slate-400">Best cost</dt>
              <dd data-testid="job-best" className="tabular-nums">
                {run.job.progress?.best_penalty_points != null ? `${run.job.progress.best_penalty_points} penalty points` : 'No valid schedule yet'}
              </dd>
            </dl>
            {run.job.progress ? (
              <progress value={run.job.progress.progress_permille} max={1000} aria-label="Job progress" className="h-2 w-full max-w-md" />
            ) : null}
            {run.stoppedAtLimit ? <p className="text-sm">Time limit reached, so the page asked the server to cancel the job.</p> : null}
            {run.job.status === 'succeeded' ? (
              <p className="text-sm">
                <Link href={`/results?job_id=${encodeURIComponent(run.job.id)}`} className="font-medium underline underline-offset-2">
                  View results
                </Link>{' '}
                <span className="text-slate-600 dark:text-slate-400">for the stripboard and cost of this run.</span>
              </p>
            ) : null}
            {run.job.status === 'failed' || run.job.status === 'cancelled' ? <JobOutcome job={run.job} /> : null}
            {pollError ? <p role="alert" className="text-sm text-red-800 dark:text-red-300">{pollError}</p> : null}
            <div>
              <h3 className="mb-1 text-sm font-semibold">Best cost over time</h3>
              <CostChart points={points} />
            </div>
          </>
        )}
      </section>
    </div>
  );
}
