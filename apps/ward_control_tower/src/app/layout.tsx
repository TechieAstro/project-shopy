import type { Metadata } from "next";
import "./globals.css";

export const metadata: Metadata = {
  title: "SHOPY Ward Command & Risk Control Tower",
  description:
    "Zimmerman Ward CVRPTW-SoC dispatch, Mtaa Wave batching, EV telemetry & ODPC Section 35 HITL.",
};

export default function RootLayout({
  children,
}: Readonly<{
  children: React.ReactNode;
}>) {
  return (
    <html lang="en">
      <body className="min-h-screen bg-[#F8FAFC] text-[#0F172A] antialiased">
        {children}
      </body>
    </html>
  );
}
