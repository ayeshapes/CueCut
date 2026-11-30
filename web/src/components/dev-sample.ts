import type { Schedule } from '@/api';

/**
 * Dev only: the mock's schedule with one violation, so the violations panel can be seen
 * without restarting the mock in its `violation` scenario. Not reachable in a production build.
 */
export async function loadViolationSample(): Promise<Schedule> {
  if (process.env.NODE_ENV === 'production') throw new Error('The violation sample is a dev tool.');
  const mod = await import('../../mock/data/sample-schedule-with-violation.json');
  // The sample carries a "$comment" key that is not part of the API's Schedule.
  const rest = Object.fromEntries(Object.entries(mod.default).filter(([key]) => key !== '$comment'));
  return rest as unknown as Schedule;
}
