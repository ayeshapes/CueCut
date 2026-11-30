// The job seed is an unsigned 64-bit integer (ADR 0004). JavaScript numbers cannot hold one
// exactly, so it is a decimal string everywhere on the page and BigInt is used only to range-check.

export const MAX_SEED = 2n ** 64n - 1n;

/** The API's Seed pattern. */
const SEED_PATTERN = /^(0|[1-9][0-9]{0,19})$/;

/** The seed as the API wants it (decimal digits, no sign, no leading zeros, at most 2^64-1), or null. */
export function parseSeed(text: string): string | null {
  const t = text.trim();
  if (!SEED_PATTERN.test(t)) return null;
  return BigInt(t) <= MAX_SEED ? t : null;
}

/**
 * A random 64-bit seed from the browser's cryptographic generator, as decimal digits.
 * Only the choice of seed is random; what the engine does with it is deterministic.
 */
export function randomSeed(fill: (a: BigUint64Array) => unknown = (a) => crypto.getRandomValues(a)): string {
  const a = new BigUint64Array(1);
  fill(a);
  return (a[0] ?? 0n).toString();
}
