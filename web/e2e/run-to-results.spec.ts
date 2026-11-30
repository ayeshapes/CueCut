import { expect, test } from '@playwright/test';
import scheduleJson from '../mock/data/sample-schedule.json';
import { formatMoney } from '../src/lib/money';

const sceneIds = scheduleJson.days.flatMap((day) => day.entries.map((e) => e.scene_id));
const { monetary, penalties } = scheduleJson.cost;

test('run a job with a 2 second limit, then see the stripboard and cost on Results', async ({ page }) => {
  expect(sceneIds).toHaveLength(12);

  await page.goto('/run');
  await page.getByLabel('Seed').fill('42');
  await page.getByLabel('Time limit (seconds)').fill('2');
  await page.getByRole('button', { name: 'Start' }).click();

  // The mock needs ten polls to finish, so the 2 second limit ends this job first: the page
  // asks for a cancel and the job reports cancelled. That is the final state we wait for.
  await expect(page.getByTestId('job-status')).toHaveText('Cancelled', { timeout: 20_000 });

  await page.getByRole('navigation', { name: 'Main' }).getByRole('link', { name: 'Results' }).click();
  await expect(page).toHaveURL(/\/results$/);

  // All 12 strips, in board order, each starting with its scene id.
  await expect(page.getByTestId('strip')).toHaveText(sceneIds.map((id) => new RegExp(`^${id}`)));

  await expect(page.getByTestId('money-total')).toHaveText(formatMoney(monetary.total.amount_minor, monetary.total.currency));
  await expect(page.getByTestId('penalty-total')).toHaveText(String(penalties.total_points));
});
