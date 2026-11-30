// Typed view of the CueCut API (docs/specs/api-v0-draft.yaml).
//
// schema.d.ts is GENERATED; do not edit it. Regenerate after any spec change:
//   npx openapi-typescript@7.13.0 docs/specs/api-v0-draft.yaml -o web/src/api/schema.d.ts
//
// Every number here is an integer on the wire (money in minor units, time as
// integer minutes plus a day index). `Seed` and schedule `hash` are strings
// because they are full 64-bit values.

import type { components, paths } from './schema';

export type { components, paths };

type Schemas = components['schemas'];

export type Instance = Schemas['Instance'];
export type Scene = Schemas['Scene'];
export type Actor = Schemas['Actor'];
export type Location = Schemas['Location'];
export type ShootingDay = Schemas['ShootingDay'];
export type Schedule = Schemas['Schedule'];
export type ScheduleDay = Schemas['ScheduleDay'];
export type SceneEntry = Schemas['SceneEntry'];
export type CostBreakdown = Schemas['CostBreakdown'];
export type Violation = Schemas['Violation'];
export type Profile = Schemas['Profile'];
export type Job = Schemas['Job'];
export type JobCreate = Schemas['JobCreate'];
export type JobProgress = Schemas['JobProgress'];
export type JobStatus = Schemas['JobStatus'];
export type Money = Schemas['Money'];
export type ErrorResponse = Schemas['ErrorResponse'];
export type ErrorCode = Schemas['ErrorCode'];
