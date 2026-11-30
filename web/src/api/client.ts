// The CueCut API client: openapi-fetch over the generated types in schema.d.ts,
// so every path, parameter, body and response is checked against the spec.
//
//   const { data, error } = await api.GET('/instance');
//   const { data } = await api.POST('/jobs', { body: { profile_id: 'default', seed: '42' } });
//
// `error` is the spec's ErrorResponse; branch on `error.error.code`, never on the message.
import createClient, { type Middleware } from 'openapi-fetch';
import { apiBaseUrl } from './config';
import { markMock } from './mock-flag';
import type { paths } from './schema';

/**
 * Sent by the mock server on every response (web/mock/src/server.ts). This is
 * what lets the top bar know on first load, before any job exists. The spec
 * itself only has `Job.mock`, which is checked below as well.
 */
export const MOCK_HEADER = 'x-cuecut-mock';

/** Marks the app as running on mock data when the API says so. Reads nothing else. */
const detectMock: Middleware = {
  async onResponse({ response, schemaPath }) {
    if (response.headers.get(MOCK_HEADER) === 'true') {
      markMock();
      return;
    }
    // Contract signal: Job.mock is present, and `true`, only on the mock server.
    if (schemaPath.startsWith('/jobs') && response.headers.get('content-type')?.includes('application/json')) {
      try {
        const body: unknown = await response.clone().json();
        if (typeof body === 'object' && body !== null && 'mock' in body && body.mock === true) markMock();
      } catch {
        // Not JSON after all. Not our concern here; the caller sees the response as usual.
      }
    }
  },
};

export function createApiClient(options: { baseUrl?: string; fetch?: typeof globalThis.fetch } = {}) {
  const client = createClient<paths>({
    baseUrl: options.baseUrl ?? apiBaseUrl(),
    ...(options.fetch ? { fetch: options.fetch } : {}),
  });
  client.use(detectMock);
  return client;
}

export const api = createApiClient();
