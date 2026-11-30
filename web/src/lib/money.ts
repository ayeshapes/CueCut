// The one place money becomes text. Input is what the API sends: an integer
// count of minor units (cents for USD) and an ISO 4217 code.
//
// Integer arithmetic only. The digits are cut out of the decimal string of the
// integer, so there is no division, no multiplication by a power of ten and
// nothing rounds. (ESLint enforces this on this file: no `/`, no `toFixed`.)
//
// Intl is used for two things only, neither of which touches the amount:
// the currency's exponent (USD 2, JPY 0, KWD 3) and where the symbol and the
// minus sign go. Output is en-US: "$1,234.56", "-$0.05", "¥100".

/** Largest amount the API can send; it bounds amount_minor so a JS client reads it exactly. */
export const MAX_MINOR = Number.MAX_SAFE_INTEGER;

const layouts = new Map<string, Intl.NumberFormat>();

function layoutFor(currency: string): Intl.NumberFormat {
  let nf = layouts.get(currency);
  if (!nf) {
    // Throws RangeError for a malformed currency code, which is a bug in the caller.
    const exponent = new Intl.NumberFormat('en-US', { style: 'currency', currency }).resolvedOptions()
      .maximumFractionDigits;
    nf = new Intl.NumberFormat('en-US', {
      style: 'currency',
      currency,
      useGrouping: false, // grouping is done below, on the digit string
      minimumFractionDigits: exponent,
      maximumFractionDigits: exponent,
    });
    layouts.set(currency, nf);
  }
  return nf;
}

/** Thousands separators on a string of digits. */
function group(digits: string): string {
  return digits.replace(/\B(?=(\d{3})+$)/g, ',');
}

/**
 * Format integer minor units in a currency.
 *
 *   formatMoney(100, 'USD')      // "$1.00"
 *   formatMoney(-5, 'USD')       // "-$0.05"
 *   formatMoney(100, 'JPY')      // "¥100"
 *
 * @throws RangeError if `amountMinor` is not a safe integer or `currency` is not a valid code.
 */
export function formatMoney(amountMinor: number, currency: string): string {
  if (!Number.isSafeInteger(amountMinor)) {
    throw new RangeError(`money amount must be an integer number of minor units within ±${MAX_MINOR}, got ${amountMinor}`);
  }
  const nf = layoutFor(currency);
  const exponent = nf.resolvedOptions().maximumFractionDigits ?? 0;

  const negative = amountMinor < 0; // -0 is not negative
  const magnitude = (negative ? -amountMinor : amountMinor).toString();
  // At least one digit before the point: 5 with exponent 2 is "005" -> "0" and "05".
  const padded = magnitude.padStart(exponent + 1, '0');
  const split = padded.length - exponent;
  const whole = group(padded.slice(0, split));
  const fraction = padded.slice(split);

  // Lay the sign and symbol out the way the currency wants, then swap in our digits.
  return nf
    .formatToParts(negative ? -1 : 1)
    .map((part) => (part.type === 'integer' ? whole : part.type === 'fraction' ? fraction : part.value))
    .join('');
}
