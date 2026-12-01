import fs from "node:fs";
import path from "node:path";
import React from "react";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import { validateUiCodeCompliance } from "@shopy/ui-kit";
import { ProducerConsoleApp } from "@/components/ProducerConsoleApp";
import {
  ProducerCakViolationError,
  reconcileB2bSettlementTotals,
  routeDualTrackB2bOrder,
  switchSkuSupplyTrack,
  updateProducerSkuPricing,
} from "@/lib/producerStore";
import { createInitialProducerConsoleState } from "@/lib/seedData";

afterEach(() => {
  cleanup();
});

describe("Portal 3: Producer Supply Console, CAK Sec 21(4) & B2B Settlement", () => {
  it("blocks CAK Section 21(4) retail price locking and supports integer-cent tier/RRP updates", () => {
    const state = createInitialProducerConsoleState();

    expect(() =>
      updateProducerSkuPricing(state, {
        skuId: "sku-sugar-50kg",
        newWholesalePackCents: 645_000,
        newNonBindingRrpUnitCents: 5_000,
        enforceRetailPriceLock: true,
      })
    ).toThrow(ProducerCakViolationError);

    expect(() =>
      updateProducerSkuPricing(state, {
        skuId: "sku-sugar-50kg",
        newWholesalePackCents: 645_000.5,
        newNonBindingRrpUnitCents: 5_000,
      })
    ).toThrow();

    const updated = updateProducerSkuPricing(state, {
      skuId: "sku-sugar-50kg",
      newWholesalePackCents: 640_000,
      newNonBindingRrpUnitCents: 4_800,
    });
    const sugar = updated.skus.find((s) => s.skuId === "sku-sugar-50kg")!;
    expect(sugar.baseWholesalePackCents).toBe(640_000);
    expect(sugar.nonBindingRrpUnitCents).toBe(4_800);
  });

  it("routes B2B orders cleanly across Track A (Direct Factory-Gate) and Track B (Authorized Distributor API)", () => {
    let state = createInitialProducerConsoleState();
    const trackARes = routeDualTrackB2bOrder(state, "b2b-wave-912");
    expect(trackARes.pendingOrders.find((o) => o.orderId === "b2b-wave-912")?.status).toBe(
      "ROUTED_TRACK_A_DEPOT"
    );

    state = switchSkuSupplyTrack(trackARes, {
      skuId: "sku-oil-20l",
      track: "AUTHORIZED_DISTRIBUTOR_API",
      distributorPartnerId: "dist-kasarani-fmcg-01",
      distributorTerritory: "Zimmerman / Roysambu",
    });
    const trackBRes = routeDualTrackB2bOrder(state, "b2b-wave-915");
    expect(trackBRes.pendingOrders.find((o) => o.orderId === "b2b-wave-915")?.status).toBe(
      "ROUTED_TRACK_B_DISTRIBUTOR"
    );
  });

  it("reconciles exact integer-cent B2B T+1 settlements without drift", () => {
    const state = createInitialProducerConsoleState();
    const rec = reconcileB2bSettlementTotals(state);
    expect(rec.exactBalanceValid).toBe(true);
    expect(rec.settledCents).toBe(3_152_000);
    expect(rec.scheduledT1Cents).toBe(6_205_500);
    expect(rec.closedLoopCreditFundedCents).toBe(9_500_000);
  });

  it("renders Non-Binding RRP terminology, switches tracks/orders, and displays telemetry & T+1 reconciliation", () => {
    render(<ProducerConsoleApp />);

    expect(screen.getByTestId("cak-compliance-banner")).toHaveTextContent(
      /Non-Binding Recommended Retail Price \(RRP\)/
    );

    // Dispatch Track A & Track B pending B2B orders
    fireEvent.click(screen.getByTestId("route-order-b2b-wave-912"));
    expect(screen.getByTestId("b2b-order-status-b2b-wave-912")).toHaveTextContent(
      "ROUTED_TRACK_A_DEPOT"
    );
    fireEvent.click(screen.getByTestId("route-order-b2b-wave-915"));
    expect(screen.getByTestId("b2b-order-status-b2b-wave-915")).toHaveTextContent(
      "ROUTED_TRACK_B_DISTRIBUTOR"
    );

    // Update wholesale & Non-Binding RRP cleanly via UI
    fireEvent.click(screen.getByTestId("edit-pricing-sku-sugar-50kg"));
    fireEvent.change(screen.getByLabelText("Non-binding RRP for sku-sugar-50kg"), {
      target: { value: "52.00" },
    });
    fireEvent.click(screen.getByTestId("save-pricing-sku-sugar-50kg"));
    expect(screen.getByTestId("rrp-value-sku-sugar-50kg")).toHaveTextContent("KES 52.00");

    // Switch to Ward Telemetry & T+1 Settlement view
    fireEvent.click(screen.getByTestId("producer-tab-telemetry"));
    expect(screen.getByTestId("settlement-reconcile-badge")).toHaveTextContent(
      "DOUBLE-ENTRY RECONCILED"
    );
    expect(screen.getByTestId("settled-net-total")).toHaveTextContent("KES 31,520.00");
  });

  it("enforces zero blinking, pulsing, gradients, or AI gimmicks across all source files", () => {
    const srcDir = path.resolve(__dirname, "../src");
    const files: string[] = [];
    const walk = (dir: string) => {
      for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) walk(full);
        else if (/\.(ts|tsx|css)$/.test(entry.name)) files.push(full);
      }
    };
    walk(srcDir);
    expect(files.length).toBeGreaterThanOrEqual(8);
    for (const file of files) {
      validateUiCodeCompliance(fs.readFileSync(file, "utf-8"), path.basename(file));
    }
  });
});
