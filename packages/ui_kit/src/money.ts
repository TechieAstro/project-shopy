/**
 * Exact 64-bit integer KES cent arithmetic & formatting.
 * Zero floating-point currency math permitted anywhere across SHOPY frontends.
 */

export type KesCents = number;

export const CENTS_PER_KES = 100;
export const KRA_TOT_RATE_BPS = 150; // 1.50% Turnover Tax
export const ANTI_SUBSIDY_THRESHOLD_CENTS = 25_000; // KES 250.00
export const MAX_SAFE_KES_CENTS = Number.MAX_SAFE_INTEGER;

export class MonetaryValidationError extends TypeError {
  constructor(message: string) {
    super(message);
    this.name = "MonetaryValidationError";
  }
}

/** Validate that amount is an exact integer (never NaN, Infinity, or fractional float). */
export function assertKesCents(
  cents: number,
  fieldName: string = "amountCents",
  allowNegative: boolean = false
): KesCents {
  if (typeof cents !== "number" || !Number.isSafeInteger(cents)) {
    throw new MonetaryValidationError(
      `${fieldName} must be a safe integer in KES cents, received ${String(cents)}`
    );
  }
  if (!allowNegative && cents < 0) {
    throw new MonetaryValidationError(`${fieldName} must be >= 0, received ${cents}`);
  }
  return cents;
}

/** Format integer KES cents as "KES 1,250.50" strictly via integer division & modulo. */
export function formatKesCents(cents: number, includePrefix: boolean = true): string {
  const valid = assertKesCents(cents, "cents", true);
  const neg = valid < 0;
  const absVal = Math.abs(valid);
  const whole = Math.trunc(absVal / CENTS_PER_KES);
  const rem = absVal % CENTS_PER_KES;
  const wholeStr = formatThousandsInt(whole);
  const remStr = rem < 10 ? `0${rem}` : `${rem}`;
  const sign = neg ? "-" : "";
  return includePrefix ? `${sign}KES ${wholeStr}.${remStr}` : `${sign}${wholeStr}.${remStr}`;
}

function formatThousandsInt(n: number): string {
  const digits = String(n);
  let out = "";
  let count = 0;
  for (let i = digits.length - 1; i >= 0; i--) {
    if (count > 0 && count % 3 === 0) {
      out = "," + out;
    }
    out = digits[i] + out;
    count += 1;
  }
  return out;
}

/**
 * Parse a decimal human-entered KES string (e.g. "250", "1,250.50", "10.5")
 * cleanly into exact integer KES cents using string arithmetic (zero floats).
 */
export function parseKesInputToCents(raw: string): KesCents {
  const cleaned = raw.replace(/,/g, "").replace(/KES/gi, "").trim();
  if (!/^\d+(\.\d{1,2})?$/.test(cleaned)) {
    throw new MonetaryValidationError(`Invalid KES currency input: "${raw}"`);
  }
  const [wholePart, fracPart = ""] = cleaned.split(".");
  const paddedFrac = (fracPart + "00").slice(0, 2);
  const total = Number(wholePart) * 100 + Number(paddedFrac);
  return assertKesCents(total, "parsedCents", false);
}

/** Compute floor(grossCents * 150 / 10_000) for KRA 1.5% Turnover Tax using BigInt. */
export function computeKraTurnoverTaxCents(grossSalesCents: KesCents): KesCents {
  const valid = assertKesCents(grossSalesCents, "grossSalesCents", false);
  const totBig = (BigInt(valid) * BigInt(KRA_TOT_RATE_BPS)) / 10_000n;
  return assertKesCents(Number(totBig), "totCents", false);
}

/** Exact integer-cent COGS preservation when breaking a bulk parent pack into kadogo units. */
export function deconsolidatePackCogsCents(
  parentPackCents: KesCents,
  conversionFactor: number
): { unitCogsCents: KesCents; remainderCents: KesCents } {
  const validCents = assertKesCents(parentPackCents, "parentPackCents", false);
  if (!Number.isSafeInteger(conversionFactor) || conversionFactor <= 0) {
    throw new MonetaryValidationError(`Invalid conversionFactor: ${conversionFactor}`);
  }
  const unitCogsCents = Math.trunc(validCents / conversionFactor);
  const remainderCents = validCents % conversionFactor;
  return { unitCogsCents, remainderCents };
}
