import { describe, expect, it } from 'vitest';
import { formatMoney } from './money';

const NBSP = '\u00a0';

describe('formatMoney (USD)', () => {
  it('formats 100 minor units as $1.00', () => {
    expect(formatMoney(100, 'USD')).toBe('$1.00');
  });

  it('formats 1 minor unit as $0.01 (leading zero before the point, not .01)', () => {
    expect(formatMoney(1, 'USD')).toBe('$0.01');
  });

  it('formats 0 as $0.00', () => {
    expect(formatMoney(0, 'USD')).toBe('$0.00');
  });

  it('formats negatives with the sign before the symbol', () => {
    expect(formatMoney(-5, 'USD')).toBe('-$0.05');
    expect(formatMoney(-123456, 'USD')).toBe('-$1,234.56');
  });

  it('formats the largest value the API can send exactly (2^53-1 minor units)', () => {
    // 9007199254740991 cents. A float round-trip would corrupt the last digits.
    expect(formatMoney(9007199254740991, 'USD')).toBe('$90,071,992,547,409.91');
    expect(formatMoney(-9007199254740991, 'USD')).toBe('-$90,071,992,547,409.91');
  });

  it('groups thousands and keeps cents', () => {
    expect(formatMoney(99, 'USD')).toBe('$0.99');
    expect(formatMoney(100000, 'USD')).toBe('$1,000.00');
    expect(formatMoney(125050, 'USD')).toBe('$1,250.50');
    expect(formatMoney(100000000, 'USD')).toBe('$1,000,000.00');
  });

  it('shows -0 as zero', () => {
    expect(formatMoney(-0, 'USD')).toBe('$0.00');
  });
});

describe('formatMoney (other currencies)', () => {
  it("uses the currency's own exponent: JPY has none, KWD has three", () => {
    expect(formatMoney(100, 'JPY')).toBe('¥100');
    expect(formatMoney(0, 'JPY')).toBe('¥0');
    expect(formatMoney(1, 'KWD')).toBe(`KWD${NBSP}0.001`);
    expect(formatMoney(-1234567, 'KWD')).toBe(`-KWD${NBSP}1,234.567`);
  });

  it('puts the symbol where en-US puts it for the currency', () => {
    expect(formatMoney(100, 'EUR')).toBe('€1.00');
    expect(formatMoney(100, 'GBP')).toBe('£1.00');
  });
});

describe('formatMoney (bad input)', () => {
  it.each([1.5, NaN, Infinity, 2 ** 53])('rejects %s: not an integer within the safe range', (bad) => {
    expect(() => formatMoney(bad, 'USD')).toThrow(RangeError);
  });

  it('rejects a malformed currency code', () => {
    expect(() => formatMoney(100, 'usd1')).toThrow(RangeError);
  });
});
