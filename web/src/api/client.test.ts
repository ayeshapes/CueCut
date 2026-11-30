import { renderHook } from '@testing-library/react';
import { beforeEach, describe, expect, it } from 'vitest';
import { createApiClient, MOCK_HEADER } from './client';
import { resetMockFlag, useIsMock } from './mock-flag';

const json = (body: unknown, headers: Record<string, string> = {}) =>
  new Response(JSON.stringify(body), { status: 200, headers: { 'content-type': 'application/json', ...headers } });

/** A client whose every request is answered by `respond`, and the URL it asked for. */
function clientAnswering(respond: () => Response) {
  const seen: string[] = [];
  const client = createApiClient({
    baseUrl: 'http://api.test/api/v1',
    fetch: async (input) => {
      seen.push((input as Request).url);
      return respond();
    },
  });
  return { client, seen };
}

const isMock = () => renderHook(() => useIsMock()).result.current;

beforeEach(() => resetMockFlag());

describe('API client', () => {
  it('prefixes every path with the base URL (the spec paths have no /api/v1)', async () => {
    const { client, seen } = clientAnswering(() => json({ items: [] }));
    await client.GET('/profiles');
    expect(seen).toEqual(['http://api.test/api/v1/profiles']);
  });

  it('is not mock when the response says nothing', async () => {
    const { client } = clientAnswering(() => json({ items: [] }));
    await client.GET('/profiles');
    expect(isMock()).toBe(false);
  });

  it(`is mock when a response carries ${MOCK_HEADER}: true, even an error`, async () => {
    const { client } = clientAnswering(
      () => new Response('{}', { status: 404, headers: { 'content-type': 'application/json', [MOCK_HEADER]: 'true' } }),
    );
    await client.GET('/instance');
    expect(isMock()).toBe(true);
  });

  it('is mock when a job says "mock": true (the spec signal)', async () => {
    const { client } = clientAnswering(() => json({ id: 'job-0001', status: 'queued', mock: true }));
    await client.GET('/jobs/{id}', { params: { path: { id: 'job-0001' } } });
    expect(isMock()).toBe(true);
  });

  it('stays mock once seen: later plain responses do not clear it', async () => {
    let mock = true;
    const { client } = clientAnswering(() => json({ items: [] }, mock ? { [MOCK_HEADER]: 'true' } : {}));
    await client.GET('/profiles');
    mock = false;
    await client.GET('/profiles');
    expect(isMock()).toBe(true);
  });

  it('leaves the response body readable for the caller', async () => {
    const { client } = clientAnswering(() => json({ items: [{ id: 'default' }] }, { [MOCK_HEADER]: 'true' }));
    const { data } = await client.GET('/profiles');
    expect(data).toEqual({ items: [{ id: 'default' }] });
  });
});
