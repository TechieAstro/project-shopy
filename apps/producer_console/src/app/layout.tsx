import type { Metadata } from "next";
import "./globals.css";

export const metadata: Metadata = {
  title: "SHOPY Producer Supply & Telemetry Console",
  description:
    "Dual-track FMCG fulfillment, ward sell-through telemetry, provenance & T+1 M-PESA B2B settlement.",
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
