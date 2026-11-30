import { buildServer } from './server';

const port = Number(process.env['PORT'] ?? 4010);
const host = process.env['HOST'] ?? '127.0.0.1';
const scenario = process.env['MOCK_SCHEDULE'] === 'violation' ? 'violation' : 'valid';
const validating = process.env['NODE_ENV'] !== 'production';

const app = buildServer({ logger: true, scenario });
await app.listen({ port, host });
app.log.info(
  `CueCut MOCK API on http://${host}:${port}/api/v1 ` +
    `(response validation ${validating ? 'on' : 'off'}, schedule scenario: ${scenario}). Not a real scheduler.`,
);
