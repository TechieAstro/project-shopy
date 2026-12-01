import path from "node:path";
import type { Config } from "tailwindcss";

const config: Config = {
  content: [
    path.join(__dirname, "src/pages/**/*.{js,ts,jsx,tsx,mdx}"),
    path.join(__dirname, "src/components/**/*.{js,ts,jsx,tsx,mdx}"),
    path.join(__dirname, "src/app/**/*.{js,ts,jsx,tsx,mdx}"),
    path.join(__dirname, "../../packages/ui_kit/src/**/*.{ts,tsx}"),
    "./src/**/*.{js,ts,jsx,tsx,mdx}",
    "../../packages/ui_kit/src/**/*.{ts,tsx}",
  ],
  blocklist: [
    "animate-pulse",
    "animate-ping",
    "animate-bounce",
    "backdrop-blur",
    "backdrop-blur-sm",
    "backdrop-blur-md",
    "backdrop-blur-lg",
  ],
  safelist: [
    {
      pattern:
        /^(bg|text|border)-shopy-(canvas|surface|surfaceMuted|chrome|chromeElevated|primary|primaryHover|emerald|emeraldSoft|ochre|ochreInk|ochreSoft|crimson|crimsonSoft|border|ink|muted)$/,
    },
    "tabular-nums",
  ],
  theme: {
    extend: {
      colors: {
        shopy: {
          canvas: "#F8FAFC",
          surface: "#FFFFFF",
          surfaceMuted: "#F1F5F9",
          chrome: "#0F172A",
          chromeElevated: "#1E293B",
          primary: "#1E3A8A",
          primaryHover: "#1D4ED8",
          emerald: "#047857",
          emeraldSoft: "#ECFDF5",
          ochre: "#B45309",
          ochreInk: "#92400E",
          ochreSoft: "#FFFBEB",
          crimson: "#B91C1C",
          crimsonSoft: "#FEF2F2",
          border: "#CBD5E1",
          ink: "#0F172A",
          muted: "#475569",
        },
      },
    },
  },
  plugins: [],
};

export default config;
