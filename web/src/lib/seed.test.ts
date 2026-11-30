import { describe, expect, it } from 'vitest';
import { MAX_SEED, parseSeed, randomSeed } from './seed';

describe('parseSeed', () => {
  it.each(['0', '1', '42', '18446744073709551615', ' 7 '])('accepts %j', (text) => {
    expect(parseSeed(text)).toBe(text.trim());
  });

  it.each(['', ' ', '-1', '+1', '1.5', '1e3', 'abc', '007', '0x10', '18446744073709551616', '99999999999999999999', '123456789012345678901'])(
    'rejects %j',
    (text) => {
      expect(parseSeed(text)).toBeNull();
    },
  );

  it('MAX_SEED is 2^64 - 1', () => {
    expect(MAX_SEED.toString()).toBe('18446744073709551615');
  });
});

describe('randomSeed', () => {
  it('turns the generator output into exact decimal digits, with no rounding', () => {
    expect(randomSeed((a) => (a[0] = 18446744073709551615n))).toBe('18446744073709551615');
    expect(randomSeed((a) => (a[0] = 9007199254740993n))).toBe('9007199254740993'); // 2^53 + 1: a double would round this
    expect(randomSeed((a) => (a[0] = 0n))).toBe('0');
  });

  it('always produces a seed the API accepts', () => {
    for (let i = 0; i < 50; i++) expect(parseSeed(randomSeed())).not.toBeNull();
  });
});
