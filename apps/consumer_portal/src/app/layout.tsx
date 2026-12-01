import type { Metadata } from "next";
import "./globals.css";

export const metadata: Metadata = {
  title: "SHOPY Consumer Storefront • Zimmerman Ward",
  description:
    "Low-bandwidth multi-duka price comparison, 2D batch provenance, Mtaa Wave M-PESA escrow & USSD/WhatsApp quick-reorder.",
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
