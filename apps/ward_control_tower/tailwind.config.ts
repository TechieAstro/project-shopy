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
          primary: "#1E3A8A",
          primaryHover: "#1D4ED8",
          emerald: "#047857",
          ochre: "#B45309",
          crimson: "#B91C1C",
          border: "#CBD5E1",
        },
      },
    },
  },
  plugins: [],
};

export default config;
