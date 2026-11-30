// The mock API: exactly the six endpoints of docs/specs/api-v0-draft.yaml,
// served from sample data. It never computes a schedule.
import Fastify, { type FastifyInstance, type FastifyReply, type FastifyRequest } from 'fastify';
import { Contract, loadContract } from './contract';
import { checkData, loadData, type MockData } from './data';
import { ApiError, envelope, httpStatus } from './errors';
import { JobStore, RNG_VERSION } from './jobs';

const PREFIX = '/api/v1';
/** Keep in step with web/src/api/client.ts. */
export const MOCK_HEADER = 'x-cuecut-mock';
const MAX_SEED = (1n << 64n) - 1n;

export interface MockOptions {
  /** Defaults to the files in web/mock/data. */
  data?: MockData;
  /** Validate every response against the OpenAPI document. Default: on unless NODE_ENV=production. */
  validateResponses?: boolean;
  /** Validate the sample data against the contract at start-up. Default: true. */
  selfCheck?: boolean;
  /** Which schedule GET /schedule serves when no job_id is given. */
  scenario?: 'valid' | 'violation';
  logger?: boolean;
}

function fail(reply: FastifyReply, code: Parameters<typeof httpStatus>[0], message: string, context?: string) {
  return reply.code(httpStatus(code)).send(envelope(code, message, context));
}

/** `/api/v1/jobs/:id/cancel` -> `/jobs/{id}/cancel`, or undefined for a route outside the API. */
function specPathOf(req: FastifyRequest): string | undefined {
  const url = req.routeOptions?.url;
  if (!url?.startsWith(PREFIX + '/')) return undefined;
  return url.slice(PREFIX.length).replace(/:(\w+)/g, '{$1}');
}

export function buildServer(opts: MockOptions = {}): FastifyInstance {
  const data = opts.data ?? loadData();
  const contract: Contract = loadContract();
  const validate = opts.validateResponses ?? process.env['NODE_ENV'] !== 'production';
  const app = Fastify({ logger: opts.logger ?? false });

  if (opts.selfCheck ?? true) {
    const problems = checkData(contract, data);
    if (problems.length > 0) throw new Error(`sample data does not match the contract:\n  ${problems.join('\n  ')}`);
  }

  const jobs = new JobStore(data.schedule);
  const committed = opts.scenario === 'violation' ? data.violationSchedule : data.schedule;

  // ---- Say so on every response, errors included, so a client can tell it is on the
  // mock before it has started a job (Job.mock only exists once there is one).
  // A header is outside the OpenAPI body contract, so the guard below ignores it.
  app.addHook('onRequest', async (_req, reply) => {
    reply.header(MOCK_HEADER, 'true');
  });

  // ---- Contract guard: a response that does not fit the OpenAPI document is a mock bug.
  if (validate) {
    app.addHook('onSend', async (req, reply, payload) => {
      const type = String(reply.getHeader('content-type') ?? '');
      if (!type.includes('application/json') || typeof payload !== 'string') return payload;
      const problems = contract.validateResponse(req.method, specPathOf(req) ?? '(no route)', reply.statusCode, JSON.parse(payload));
      if (problems.length === 0) return payload;
      req.log.error({ problems }, 'mock response violates the contract');
      reply.code(500);
      return JSON.stringify(
        envelope('INTERNAL', `mock response violates the contract: ${problems.join('; ')}`, `${req.method} ${req.url}`),
      );
    });
  }

  // ---- Every failure leaves as the one error envelope.
  app.setErrorHandler((err, req, reply) => {
    if (err instanceof ApiError) return fail(reply, err.code, err.message, err.context);
    const status = (err as { statusCode?: number }).statusCode;
    if (status !== undefined && status >= 400 && status < 500) {
      return fail(reply, 'INVALID_ARGUMENT', err instanceof Error ? err.message : 'bad request');
    }
    req.log.error(err);
    return fail(reply, 'INTERNAL', 'internal error in the mock server');
  });
  app.setNotFoundHandler((req, reply) => fail(reply, 'NOT_FOUND', 'no such endpoint', `${req.method} ${req.url}`));

  app.register(
    async (api) => {
      api.get('/instance', async () => data.instance);

      api.get('/profiles', async () => data.profiles);

      api.get('/schedule', async (req) => {
        const jobId = (req.query as { job_id?: unknown }).job_id;
        if (jobId === undefined) return committed;
        const bad = contract.validateSchema('JobId', jobId);
        if (bad.length > 0) throw new ApiError('INVALID_ARGUMENT', `job_id ${bad.join('; ')}`, 'job_id');
        const rec = jobs.get(jobId as string);
        if (!rec) throw new ApiError('NOT_FOUND', 'job does not exist', `job ${String(jobId)}`);
        if (!jobs.isSucceeded(rec)) throw new ApiError('NOT_FOUND', 'job has produced no schedule', `job ${rec.id}`);
        // The sample schedule, labelled with the job that "made" it. Nothing is computed.
        return { ...data.schedule, job_id: rec.id, seed: rec.seed, rng_version: RNG_VERSION };
      });

      api.post('/jobs', async (req, reply) => {
        const bad = contract.validateSchema('JobCreate', req.body);
        if (bad.length > 0) throw new ApiError('INVALID_ARGUMENT', `request body ${bad.join('; ')}`);
        const { profile_id, seed } = req.body as { profile_id: string; seed: string };
        if (BigInt(seed) > MAX_SEED) throw new ApiError('INVALID_ARGUMENT', 'seed must be at most 18446744073709551615', 'seed');
        if (!data.profiles.items.some((p) => p.id === profile_id)) {
          throw new ApiError('NOT_FOUND', 'profile does not exist', `profile ${profile_id}`);
        }
        const rec = jobs.create(profile_id, seed);
        return reply.code(202).header('Location', `${PREFIX}/jobs/${rec.id}`).send(jobs.view(rec));
      });

      api.get('/jobs/:id', async (req) => {
        const { id } = req.params as { id: string };
        const rec = jobs.get(id);
        if (!rec) throw new ApiError('NOT_FOUND', 'job does not exist', `job ${id}`);
        jobs.poll(rec); // each poll advances the scripted run
        return jobs.view(rec);
      });

      api.post('/jobs/:id/cancel', async (req) => {
        const { id } = req.params as { id: string };
        const rec = jobs.get(id);
        if (!rec) throw new ApiError('NOT_FOUND', 'job does not exist', `job ${id}`);
        jobs.cancel(rec);
        return jobs.view(rec);
      });
    },
    { prefix: PREFIX },
  );

  return app;
}
