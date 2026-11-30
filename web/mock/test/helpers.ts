import type { FastifyInstance, LightMyRequestResponse } from 'fastify';
import { expect } from 'vitest';
import { loadContract } from '../src/contract';
import { TIME_LIMIT_STEPS } from '../src/jobs';

export const contract = loadContract();
export const API = '/api/v1';

/** Assert a response body is valid against the OpenAPI document, independently of the server's own guard. */
export function expectValid(res: LightMyRequestResponse, method: string, specPath: string): unknown {
  const body = res.json();
  const problems = contract.validateResponse(method, specPath, res.statusCode, body);
  expect(problems, `${method} ${specPath} -> ${res.statusCode}`).toEqual([]);
  return body;
}

export async function createJob(app: FastifyInstance, seed: string, profile_id = 'default') {
  const res = await app.inject({ method: 'POST', url: `${API}/jobs`, payload: { profile_id, seed } });
  expect(res.statusCode).toBe(202);
  return res.json() as { id: string };
}

export async function poll(app: FastifyInstance, id: string) {
  const res = await app.inject({ method: 'GET', url: `${API}/jobs/${id}` });
  expect(res.statusCode).toBe(200);
  return res.json() as {
    status: string;
    cancel_requested: boolean;
    mock: boolean;
    progress: { phase: string; progress_permille: number; best_penalty_points: number | null } | null;
  };
}

/** Poll until the job is final; returns every polled view. */
export async function runToEnd(app: FastifyInstance, id: string) {
  const views = [];
  for (let i = 0; i < TIME_LIMIT_STEPS + 2; i++) {
    const v = await poll(app, id);
    views.push(v);
    if (['succeeded', 'failed', 'cancelled'].includes(v.status)) break;
  }
  return views;
}

export function costsOf(views: Awaited<ReturnType<typeof runToEnd>>): number[] {
  return views.flatMap((v) => (v.progress?.best_penalty_points == null ? [] : [v.progress.best_penalty_points]));
}
