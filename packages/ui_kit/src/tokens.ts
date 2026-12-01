/**
 * Authoritative Design Tokens for Project SHOPY Enterprise Portals.
 * Palette strictly enforces Crisp Alabaster / Deep Slate Navy / Institutional Cobalt
 * with zero glowing gradients, blinking/pulsing animations, or glassmorphism.
 */

export const SHOPY_PALETTE = {
  canvas: "#F8FAFC", // Crisp Alabaster
  surface: "#FFFFFF", // Pure Surface
  surfaceMuted: "#F1F5F9",
  chrome: "#0F172A", // Deep Slate Navy
  chromeElevated: "#1E293B",
  primary: "#1E3A8A", // Institutional Cobalt
  primaryHover: "#1D4ED8",
  emerald: "#047857", // Kenyan Emerald
  emeraldSoft: "#ECFDF5",
  ochre: "#B45309", // Warm Ochre (white text on #B45309 is 5.02:1; #92400E text on #FFFBEB is 7.05:1)
  ochreInkOnSoft: "#92400E",
  ochreSoft: "#FFFBEB",
  crimson: "#B91C1C", // Crimson
  crimsonSoft: "#FEF2F2",
  border: "#CBD5E1", // Cool Slate Hairline
  inkPrimary: "#0F172A",
  inkMuted: "#475569",
  inkOnDark: "#FFFFFF",
} as const;

export const PROHIBITED_UI_PATTERNS: readonly RegExp[] = [
  new RegExp(["animate", "pulse"].join("-"), "i"),
  new RegExp(["animate", "ping"].join("-"), "i"),
  new RegExp(["animate", "bounce"].join("-"), "i"),
  new RegExp(["backdrop", "blur"].join("-"), "i"),
  /backdrop-filter\s*:/i,
  /text-shadow\s*:.*(glow|0\s+0\s+\d+px)/i,
  /@keyframes\s+(pulse|blink|ping|glow|shimmer|sparkle)/i,
  /animation\s*:.*\b(pulse|blink|ping|infinite)\b/i,
  /sparkles?/i,
];

function hexToRgb(hex: string): [number, number, number] {
  const clean = hex.replace("#", "").trim();
  if (!/^[0-9a-fA-F]{6}$/.test(clean)) {
    throw new Error(`Invalid hex color: ${hex}`);
  }
  const r = parseInt(clean.slice(0, 2), 16) / 255;
  const g = parseInt(clean.slice(2, 4), 16) / 255;
  const b = parseInt(clean.slice(4, 6), 16) / 255;
  return [r, g, b];
}

function linearizeChannel(c: number): number {
  return c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4;
}

export function relativeLuminance(hex: string): number {
  const [r, g, b] = hexToRgb(hex);
  return 0.2126 * linearizeChannel(r) + 0.7152 * linearizeChannel(g) + 0.0722 * linearizeChannel(b);
}

/** Compute exact WCAG 2.1 contrast ratio in [1, 21]. */
export function contrastRatio(foregroundHex: string, backgroundHex: string): number {
  const l1 = relativeLuminance(foregroundHex);
  const l2 = relativeLuminance(backgroundHex);
  const lighter = Math.max(l1, l2);
  const darker = Math.min(l1, l2);
  return (lighter + 0.05) / (darker + 0.05);
}

export function assertWcagAAContrast(
  foregroundHex: string,
  backgroundHex: string,
  minRatio: number = 4.5
): number {
  const ratio = contrastRatio(foregroundHex, backgroundHex);
  if (ratio < minRatio) {
    throw new Error(
      `WCAG AA contrast violation: ${foregroundHex} on ${backgroundHex} is ${ratio.toFixed(2)}:1 (< ${minRatio}:1)`
    );
  }
  return ratio;
}

export function validateUiCodeCompliance(sourceText: string, fileLabel: string = "source"): void {
  for (const pat of PROHIBITED_UI_PATTERNS) {
    const match = sourceText.match(pat);
    if (match) {
      throw new Error(
        `Prohibited UI gimmick/animation detected in ${fileLabel}: matched '${match[0]}'`
      );
    }
  }
}

export const NON_BINDING_RRP_LABEL = {
  en: "Non-Binding Recommended Retail Price (RRP)",
  sw: "Bei Elekezi Isiyolazimisha (RRP)",
} as const;
