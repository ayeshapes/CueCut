// API location. Pure module (no Next or browser imports) so next.config.ts can share it.

/** Origin of the CueCut API, no path and no trailing slash. */
export const API_BASE: string = (process.env.NEXT_PUBLIC_API_BASE?.trim() || 'http://localhost:4010').replace(/\/+$/, '');

/** Every endpoint lives under this prefix (servers[0].url in docs/specs/api-v0-draft.yaml). */
export const API_PREFIX = '/api/v1';

/**
 * Where the generated client sends requests.
 *
 * In the browser: same origin. next.config.ts rewrites /api/v1/* to API_BASE,
 * because the mock sends no CORS headers (web/mock/README.md: "proxy through
 * the web dev server"). On the server there is no origin to be relative to, so
 * it goes to API_BASE directly.
 */
export function apiBaseUrl(): string {
  return typeof window === 'undefined' ? `${API_BASE}${API_PREFIX}` : API_PREFIX;
}
