// Deterministic PRNG for the MOCK's scripted cost curve only. This is NOT the
// engine's generator (ADR 0004 uses xoshiro256**); the mock never needs to
// match it. SplitMix64 on BigInt gives the same stream on every platform.
const MASK = (1n << 64n) - 1n;

export function splitmix64(seed: bigint): () => bigint {
  let s = seed & MASK;
  return () => {
    s = (s + 0x9e3779b97f4a7c15n) & MASK;
    let z = s;
    z = ((z ^ (z >> 30n)) * 0xbf58476d1ce4e5b9n) & MASK;
    z = ((z ^ (z >> 27n)) * 0x94d049bb133111ebn) & MASK;
    return z ^ (z >> 31n);
  };
}

/** Integer in [0, n). Modulo bias is irrelevant for a mock. */
export function below(next: () => bigint, n: number): number {
  return Number(next() % BigInt(n));
}
