// Sample data served by the mock. sample-instance.json is a copy of tests/fixtures/sample.json
// (tools/check_sample_sync.py fails when they differ). TODO(M1-18): the other three files become
// engine fixtures later.
import { readFileSync } from 'node:fs';
import type { components } from '../../src/api/index';
import type { Contract } from './contract';

type S = components['schemas'];
export interface MockData {
  instance: S['Instance'];
  schedule: S['Schedule'];
  violationSchedule: S['Schedule'];
  profiles: S['ProfileList'];
}

function readSample<T>(name: string): T {
  const raw = JSON.parse(readFileSync(new URL(`../data/${name}.json`, import.meta.url), 'utf8')) as Record<
    string,
    unknown
  >;
  delete raw['$comment']; // the TODO marker is not part of the contract
  return raw as T;
}

export function loadData(): MockData {
  return {
    instance: readSample('sample-instance'),
    schedule: readSample('sample-schedule'),
    violationSchedule: readSample('sample-schedule-with-violation'),
    profiles: readSample('sample-profiles'),
  };
}

/** Fail fast when a sample file no longer fits the contract. */
export function checkData(contract: Contract, data: MockData): string[] {
  const out: string[] = [];
  const check = (file: string, schema: string, body: unknown) =>
    contract.validateSchema(schema, body).forEach((e) => out.push(`${file}: ${e}`));
  check('sample-instance.json', 'Instance', data.instance);
  check('sample-schedule.json', 'Schedule', data.schedule);
  check('sample-schedule-with-violation.json', 'Schedule', data.violationSchedule);
  check('sample-profiles.json', 'ProfileList', data.profiles);
  return out;
}
