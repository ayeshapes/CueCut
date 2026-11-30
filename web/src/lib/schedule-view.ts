import type { Money, SceneEntry, Violation } from '@/api';

export type TimelineItem =
  | { kind: 'gap'; start: number; end: number; minutes: number }
  | { kind: 'scene'; entry: SceneEntry; overlapsPrevious: boolean };

/**
 * A day's entries in time order, with the idle gaps between them. When the day's working
 * window is known, the gap before the first scene and after the last one are included too.
 * Integer minutes throughout; an overlap is flagged, never hidden.
 */
export function buildTimeline(entries: readonly SceneEntry[], window?: { start: number; end: number }): TimelineItem[] {
  const sorted = [...entries].sort((a, b) => a.start_minute - b.start_minute || a.end_minute - b.end_minute);
  const items: TimelineItem[] = [];
  let cursor = window ? window.start : null;
  for (const entry of sorted) {
    let overlapsPrevious = false;
    if (cursor !== null) {
      if (entry.start_minute > cursor) {
        items.push({ kind: 'gap', start: cursor, end: entry.start_minute, minutes: entry.start_minute - cursor });
      } else if (entry.start_minute < cursor && items.some((i) => i.kind === 'scene')) {
        overlapsPrevious = true;
      }
    }
    items.push({ kind: 'scene', entry, overlapsPrevious });
    cursor = cursor === null ? entry.end_minute : Math.max(cursor, entry.end_minute);
  }
  if (window && cursor !== null && cursor < window.end) {
    items.push({ kind: 'gap', start: cursor, end: window.end, minutes: window.end - cursor });
  }
  return items;
}

/** Sum of integer minor units. Null for no amounts, mixed currencies, or a sum past the safe-integer range. */
export function sumMoney(amounts: readonly Money[]): Money | null {
  const first = amounts[0];
  if (!first) return null;
  let total = 0;
  for (const a of amounts) {
    if (a.currency !== first.currency) return null;
    total += a.amount_minor;
    if (!Number.isSafeInteger(total)) return null;
  }
  return { amount_minor: total, currency: first.currency };
}

/** Violations that belong to this scene on this day (a violation without a day applies to the scene wherever it is). */
export function violationsFor(violations: readonly Violation[], sceneId: string, day: number): Violation[] {
  return violations.filter((v) => v.scene_id === sceneId && (v.day === undefined || v.day === day));
}
