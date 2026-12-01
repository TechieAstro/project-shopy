import { describe, expect, it } from "vitest";
import {
  NON_BINDING_RRP_LABEL,
  SHOPY_PALETTE,
  assertWcagAAContrast,
  contrastRatio,
  validateUiCodeCompliance,
} from "../src/tokens";
import {
  MonetaryValidationError,
  assertKesCents,
  computeKraTurnoverTaxCents,
  deconsolidatePackCogsCents,
  formatKesCents,
  parseKesInputToCents,
} from "../src/money";

describe("@shopy/ui-kit tokens & integer currency", () => {
  it("enforces >= 4.5:1 WCAG AA contrast across institutional palette pairs", () => {
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkPrimary, SHOPY_PALETTE.canvas)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkPrimary, SHOPY_PALETTE.surface)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkMuted, SHOPY_PALETTE.surface)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkOnDark, SHOPY_PALETTE.chrome)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkOnDark, SHOPY_PALETTE.primary)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkOnDark, SHOPY_PALETTE.emerald)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkOnDark, SHOPY_PALETTE.ochre)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.inkOnDark, SHOPY_PALETTE.crimson)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.emerald, SHOPY_PALETTE.emeraldSoft)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.ochreInkOnSoft, SHOPY_PALETTE.ochreSoft)).toBeGreaterThanOrEqual(4.5);
    expect(assertWcagAAContrast(SHOPY_PALETTE.crimson, SHOPY_PALETTE.crimsonSoft)).toBeGreaterThanOrEqual(4.5);
    expect(contrastRatio("#FFFFFF", "#1E3A8A")).toBeGreaterThan(8.0);
  });

  it("rejects prohibited blinking, pulsing, sparkle, or glassmorphism styles", () => {
    expect(() => validateUiCodeCompliance('<div className="bg-white border" />', "clean.tsx")).not.toThrow();
    expect(() => validateUiCodeCompliance('<span className="animate-pulse" />', "bad.tsx")).toThrow();
    expect(() => validateUiCodeCompliance('<div className="backdrop-blur-md" />', "bad2.tsx")).toThrow();
    expect(() => validateUiCodeCompliance('<SparklesIcon />', "bad3.tsx")).toThrow();
  });

  it("computes and formats exact integer KES cents with zero floats", () => {
    expect(formatKesCents(1_000)).toBe("KES 10.00");
    expect(formatKesCents(25_000)).toBe("KES 250.00");
    expect(formatKesCents(123_456_789)).toBe("KES 1,234,567.89");
    expect(formatKesCents(-5_050)).toBe("-KES 50.50");

    expect(parseKesInputToCents("KES 1,250.50")).toBe(125_050);
    expect(parseKesInputToCents("20")).toBe(2_000);
    expect(() => parseKesInputToCents("10.123")).toThrow(MonetaryValidationError);
    expect(() => assertKesCents(12.34)).toThrow(MonetaryValidationError);

    // 1.5% KRA Turnover Tax exact BigInt math
    expect(computeKraTurnoverTaxCents(100_000)).toBe(1_500);
    expect(computeKraTurnoverTaxCents(199)).toBe(2);

    // Parent-child kadogo COGS conservation (e.g. KES 6,501.00 / 100 units = 650100 / 100 = 6501, rem 0; 650050 / 100 = 6500, rem 50)
    const split = deconsolidatePackCogsCents(650_050, 100);
    expect(split.unitCogsCents * 100 + split.remainderCents).toBe(650_050);
    expect(NON_BINDING_RRP_LABEL.en).toBe("Non-Binding Recommended Retail Price (RRP)");
    expect(NON_BINDING_RRP_LABEL.sw).toBe("Bei Elekezi Isiyolazimisha (RRP)");
  });
});
