import fs from "node:fs";
import path from "node:path";
import React from "react";
import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import {
  formatKesCents,
  validateUiCodeCompliance,
} from "@shopy/ui-kit";
import { DukaPosTerminal } from "@/components/DukaPosTerminal";
import { OfflineDukaLedger } from "@/lib/offlineLedger";
import { MemoryKeyValueStore } from "@/lib/storage";
import { verifyMerkleChainLinks } from "@/lib/merkle";

afterEach(() => {
  cleanup();
});

describe("Portal 1: Duka POS Offline Ledger, Merkle Chain & CAK/ODPC Rules", () => {
  it("records offline POS sales under 50ms with exact KRA 1.5% TOT and valid SHA-256 Merkle chain", async () => {
    const ledger = new OfflineDukaLedger(new MemoryKeyValueStore());
    await ledger.hydrate();

    const ev1 = await ledger.recordPosSale({
      lines: [
        { skuId: "sku-sugar-kadogo-50", quantity: 2 }, // 2 * 5,000 = 10,000 cents (KES 100.00)
        { skuId: "sku-detergent-kadogo-10", quantity: 5 }, // 5 * 1,000 = 5,000 cents (KES 50.00)
      ],
      paymentMethod: "CASH",
    });

    const snap1 = ledger.getSnapshot();
    expect(snap1.lastLocalWriteLatencyMs).toBeLessThan(50);
    expect(ev1.amountCents).toBe(15_000);
    expect(ev1.kraTotCents).toBe(225); // 1.5% of KES 150.00 = KES 2.25
    expect(ev1.syncStatus).toBe("QUEUED_OFFLINE");

    const ev2 = await ledger.recordPosSale({
      lines: [{ skuId: "sku-unga-2kg", quantity: 1 }], // 16,500 cents
      paymentMethod: "DIGITAL_DENI",
      deniAccountId: "deni-001",
    });
    expect(ev2.amountCents).toBe(16_500);
    expect(ev2.kraTotCents).toBe(247); // floor(16500 * 150 / 10000) = 247

    const snap2 = ledger.getSnapshot();
    expect(snap2.totalSalesTodayCents).toBe(31_500);
    expect(snap2.kraTotAccruedCents).toBe(472);
    expect(snap2.deniAccounts.find((d) => d.id === "deni-001")?.balanceCents).toBe(35_000 + 16_500);
    expect(await ledger.verifyLocalMerkleIntegrity()).toBe(true);

    // Tampering a hash breaks verification immediately
    const tamperedOutbox = structuredClone(snap2.outbox);
    tamperedOutbox[0].payloadHashHex = "f".repeat(64);
    expect(await verifyMerkleChainLinks(tamperedOutbox)).toBe(false);
  });

  it("handles parent-child kadogo bulk deconsolidation conserving exact integer-cent COGS", async () => {
    const ledger = new OfflineDukaLedger(new MemoryKeyValueStore());
    await ledger.hydrate();

    const childBefore = ledger
      .getSnapshot()
      .inventory.find((s) => s.skuId === "sku-oil-kadogo-20")!;
    const parentBefore = ledger.getSnapshot().inventory.find((s) => s.skuId === "sku-oil-20l")!;

    // Sell 20 loose oil units when only 16 unreserved units exist (18 - 2 reserved) -> auto-breaks 1 jerrycan (+280)
    await ledger.recordPosSale({
      lines: [{ skuId: "sku-oil-kadogo-20", quantity: 20 }],
      paymentMethod: "MPESA_BUY_GOODS",
    });

    const snapAfter = ledger.getSnapshot();
    const childAfter = snapAfter.inventory.find((s) => s.skuId === "sku-oil-kadogo-20")!;
    const parentAfter = snapAfter.inventory.find((s) => s.skuId === "sku-oil-20l")!;

    expect(parentAfter.availableBaseUnits).toBe(parentBefore.availableBaseUnits - 1);
    expect(childAfter.availableBaseUnits).toBe(
      childBefore.availableBaseUnits + childBefore.conversionFactor - 20
    );
    expect(Number.isSafeInteger(childAfter.unitCogsCents)).toBe(true);
    expect(Number.isSafeInteger(childAfter.cogsRemainderCents)).toBe(true);
  });

  it("enforces autonomous merchant pricing, SMS Deni queueing, B2B restock approval, and idempotent sync", async () => {
    const ledger = new OfflineDukaLedger(new MemoryKeyValueStore());
    await ledger.hydrate();

    // CAK Sec 21(4): merchant freely sets price far below/above non-binding RRP
    const edited = await ledger.updateMerchantRetailPrice("sku-unga-2kg", 15_200);
    expect(edited.retailPriceCents).toBe(15_200);
    expect(edited.nonBindingRrpCents).toBe(17_000);

    await ledger.queueDeniSmsReminder("deni-001", "sw");
    await ledger.recordDeniRepayment("deni-001", 5_000);
    await ledger.approveDraftRestockCart();

    const syncedFirst = await ledger.syncPendingOutbox();
    expect(syncedFirst).toBe(3);
    expect(await ledger.syncPendingOutbox()).toBe(0);
  });

  it("renders kadogo 48px+ keys, updates live integer-cent KPIs, and toggles EN/SW cleanly", async () => {
    const ledger = new OfflineDukaLedger(new MemoryKeyValueStore());
    await ledger.hydrate();

    render(<DukaPosTerminal ledgerInstance={ledger} />);

    // Quick kadogo KES 10, KES 20, KES 50 buttons exist with >= 48px targets
    const btn10 = screen.getByTestId("kadogo-quick-1000");
    const btn20 = screen.getByTestId("kadogo-quick-2000");
    const btn50 = screen.getByTestId("kadogo-quick-5000");
    expect(btn10.className).toContain("min-h-[60px]");

    fireEvent.click(btn10);
    fireEvent.click(btn20);
    fireEvent.click(btn50);
    expect(screen.getByTestId("basket-total-kes")).toHaveTextContent(formatKesCents(8_000));

    fireEvent.click(screen.getByRole("button", { name: "Cash Sale" }));
    await waitFor(() => {
      expect(screen.getByTestId("kpi-sales-today")).toHaveTextContent("KES 80.00");
      expect(screen.getByTestId("kpi-kra-reserve")).toHaveTextContent("KES 1.20");
    });

    // Toggle to Kiswahili and inspect all required labels
    fireEvent.click(screen.getByTestId("locale-toggle-btn"));
    expect(screen.getByTestId("nav-tab-pos")).toHaveTextContent("Mauzo ya Leo");
    expect(screen.getByTestId("nav-tab-deni")).toHaveTextContent("Deni la Wateja");
    expect(screen.getByTestId("nav-tab-kra")).toHaveTextContent("Akiba ya KRA");
    expect(screen.getByTestId("nav-tab-restock")).toHaveTextContent("Agiza Stoo");
    expect(screen.getAllByText(/Bei Elekezi Isiyolazimisha \(RRP\)/i).length).toBeGreaterThan(0);

    // Switch back to English and verify RRP label
    fireEvent.click(screen.getByTestId("locale-toggle-btn"));
    expect(screen.getAllByText(/Non-Binding Recommended Retail Price \(RRP\)/i).length).toBeGreaterThan(0);
  });

  it("contains zero prohibited animations, glassmorphism, or contact-scraping permissions", () => {
    const srcDir = path.resolve(__dirname, "../src");
    const filesToScan: string[] = [];
    const walk = (dir: string) => {
      for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) walk(full);
        else if (/\.(ts|tsx|css)$/.test(entry.name)) filesToScan.push(full);
      }
    };
    walk(srcDir);
    expect(filesToScan.length).toBeGreaterThanOrEqual(6);

    for (const file of filesToScan) {
      const content = fs.readFileSync(file, "utf-8");
      validateUiCodeCompliance(content, path.basename(file));
    }

    const manifestRaw = fs.readFileSync(
      path.resolve(__dirname, "../public/manifest.webmanifest"),
      "utf-8"
    );
    const manifest = JSON.parse(manifestRaw);
    expect(manifest.permissions).toEqual([]);
    expect(manifestRaw).not.toMatch(/READ_CONTACTS|GET_ACCOUNTS/i);
  });
});
