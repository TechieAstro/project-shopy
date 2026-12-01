import type { Config } from "tailwindcss";

const config: Config = {
  content: [
    "./src/pages/**/*.{js,ts,jsx,tsx,mdx}",
    "./src/components/**/*.{js,ts,jsx,tsx,mdx}",
    "./src/app/**/*.{js,ts,jsx,tsx,mdx}",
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
