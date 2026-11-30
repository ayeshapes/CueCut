import { defineConfig, devices } from '@playwright/test';

const APP_PORT = 3100;
const MOCK_PORT = 4010;
const APP_URL = `http://127.0.0.1:${APP_PORT}`;
const MOCK_URL = `http://127.0.0.1:${MOCK_PORT}`;

// `npm run e2e` starts the mock API and the production build of the app itself, runs the
// tests in e2e/, and stops both. Nothing needs to be running beforehand; if something is
// already listening on 4010 or 3100 the run fails instead of talking to it.
export default defineConfig({
  testDir: './e2e',
  timeout: 60_000,
  workers: 1,
  reporter: [['list']],
  use: { baseURL: APP_URL, trace: 'retain-on-failure' },
  projects: [{ name: 'chromium', use: { ...devices['Desktop Chrome'] } }],
  webServer: [
    {
      command: 'npm run mock',
      cwd: './mock',
      env: { PORT: String(MOCK_PORT), HOST: '127.0.0.1' },
      url: `${MOCK_URL}/api/v1/profiles`,
      reuseExistingServer: false,
      timeout: 60_000,
    },
    {
      // NEXT_PUBLIC_API_BASE is read at build time, so it is set for the build and the server.
      command: `npm run build && npx next start --hostname 127.0.0.1 --port ${APP_PORT}`,
      env: { NEXT_PUBLIC_API_BASE: MOCK_URL },
      url: APP_URL,
      reuseExistingServer: false,
      timeout: 240_000,
    },
  ],
});
