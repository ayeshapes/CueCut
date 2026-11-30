// Scripted fake jobs. Nothing here schedules anything: a job is a counter of
// polls, and every number it reports comes from a seeded script.
import type { components } from '../../src/api/index';
import { below, splitmix64 } from './prng';

type S = components['schemas'];
type Job = S['Job'];
type JobProgress = S['JobProgress'];

/**
 * The mock's "time limit", counted in polls rather than seconds so runs are
 * deterministic and tests need no clock. Poll 1..9 report `running`; poll 10
 * reports `succeeded`.
 */
export const TIME_LIMIT_STEPS = 10;
/** First poll that reports a best cost; before that no valid schedule exists yet. */
export const FIRST_COST_STEP = 2;
export const RNG_VERSION = 1;

/**
 * Best penalty points at polls FIRST_COST_STEP..TIME_LIMIT_STEPS for a seed:
 * integers, non-increasing, ending at `finalPenalty` (the sample schedule's
 * cost). Same seed, same sequence; different seeds usually differ.
 */
export function bestPenaltySequence(seed: bigint, finalPenalty: number): number[] {
  const next = splitmix64(seed);
  const gap = 600 + below(next, 2400); // how much worse the first valid schedule is
  const steps = TIME_LIMIT_STEPS - FIRST_COST_STEP + 1; // 9 values
  const middle = Array.from({ length: steps - 2 }, () => below(next, gap + 1)).sort((a, b) => b - a);
  return [finalPenalty + gap, ...middle.map((v) => finalPenalty + v), finalPenalty];
}

function phaseAt(poll: number): JobProgress['phase'] {
  if (poll <= 1) return 'LOADING';
  if (poll === 2) return 'CONSTRUCTING';
  if (poll < TIME_LIMIT_STEPS) return 'IMPROVING';
  return 'VALIDATING';
}

interface JobRecord {
  id: string;
  profileId: string;
  seed: string;
  polls: number;
  cancelRequested: boolean;
  cancelled: boolean;
  costs: number[];
}

export class JobStore {
  private readonly jobs = new Map<string, JobRecord>();
  private counter = 0;

  constructor(
    private readonly schedule: S['Schedule'],
  ) {}

  create(profileId: string, seed: string): JobRecord {
    this.counter += 1;
    const id = `job-${String(this.counter).padStart(4, '0')}`;
    const final = this.schedule.cost?.penalties.total_points ?? 0;
    const rec: JobRecord = {
      id,
      profileId,
      seed,
      polls: 0,
      cancelRequested: false,
      cancelled: false,
      costs: bestPenaltySequence(BigInt(seed), final),
    };
    this.jobs.set(id, rec);
    return rec;
  }

  get(id: string): JobRecord | undefined {
    return this.jobs.get(id);
  }

  /** One poll advances the run by one step. A pending cancel takes effect on the next poll. */
  poll(rec: JobRecord): void {
    if (this.isFinal(rec)) return;
    if (rec.cancelRequested) rec.cancelled = true;
    else rec.polls += 1;
  }

  /** Idempotent. Queued jobs cancel at once; running jobs on their next poll; final jobs are untouched. */
  cancel(rec: JobRecord): void {
    if (this.isFinal(rec)) return;
    if (rec.polls === 0) rec.cancelled = true;
    else rec.cancelRequested = true;
  }

  isFinal(rec: JobRecord): boolean {
    return rec.cancelled || rec.polls >= TIME_LIMIT_STEPS;
  }

  isSucceeded(rec: JobRecord): boolean {
    return !rec.cancelled && rec.polls >= TIME_LIMIT_STEPS;
  }

  view(rec: JobRecord): Job {
    const status: Job['status'] = rec.cancelled
      ? 'cancelled'
      : rec.polls === 0
        ? 'queued'
        : rec.polls >= TIME_LIMIT_STEPS
          ? 'succeeded'
          : 'running';
    const progress: JobProgress | null =
      rec.polls === 0
        ? null
        : {
            phase: phaseAt(rec.polls),
            progress_permille: Math.floor((1000 * rec.polls) / TIME_LIMIT_STEPS),
            iterations: rec.polls * 250,
            best_penalty_points: rec.polls >= FIRST_COST_STEP ? (rec.costs[rec.polls - FIRST_COST_STEP] ?? null) : null,
          };
    return {
      id: rec.id,
      status,
      profile_id: rec.profileId,
      seed: rec.seed,
      rng_version: RNG_VERSION,
      cancel_requested: rec.cancelRequested || rec.cancelled,
      mock: true,
      progress,
      error: null,
      result:
        status === 'succeeded'
          ? { total_scenes: this.schedule.total_scenes, hash: this.schedule.hash, cost: this.schedule.cost ?? null }
          : null,
    };
  }
}
