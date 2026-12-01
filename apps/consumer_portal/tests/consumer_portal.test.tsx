import fs from "node:fs";
import path from "node:path";
import React from "react";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import { validateUiCodeCompliance } from "@shopy/ui-kit";
import { ConsumerPortalApp } from "@/components/ConsumerPortalApp";
import {
  AntiSubsidyCheckoutError,
  EscrowDisputeError,
  confirmDoorstepOtpDelivery,
  createEscrowOrder,
  getAllowedDeliveryModes,
  submit30MinPhotoRefundClaim,
} from "@/lib/consumerStore";
import { INITIAL_CONSUMER_ADDRESS } from "@/lib/seedData";
import { evaluateUssdSessionInput } from "@/lib/ussdEngine";

afterEach(() => {
  cleanup();
});

describe("Portal 4: Consumer Storefront, Sub-KES 250 Mtaa Wave Lock & USSD Channel", () => {
  it("enforces hard sub-KES 250 Mtaa Wave lock and unlocks Express EV at >= KES 250.00", () => {
    expect(getAllowedDeliveryModes(24_999)).toEqual({
      allowedModes: ["MTAA_WAVE_30M"],
      isMtaaWaveLocked: true,
    });
    expect(getAllowedDeliveryModes(25_000)).toEqual({
      allowedModes: ["MTAA_WAVE_30M", "EXPRESS_EV"],
      isMtaaWaveLocked: false,
    });

    const sub250Items = [
      {
        skuId: "sku-sugar-kadogo-50",
        productName: "Kabras Sugar Kadogo (500g Scoop)",
        dukaId: "duka-zim-001",
        dukaName: "Kwa Mama Njeri Enterprises",
        unitPriceCents: 4_800,
        quantity: 2, // KES 96.00 < KES 250.00
      },
    ];

    expect(() =>
      createEscrowOrder({
        orderSeq: 1,
        items: sub250Items,
        address: INITIAL_CONSUMER_ADDRESS,
        requestedMode: "EXPRESS_EV",
      })
    ).toThrow(AntiSubsidyCheckoutError);

    const waveOrder = createEscrowOrder({
      orderSeq: 1,
      items: sub250Items,
      address: INITIAL_CONSUMER_ADDRESS,
      requestedMode: "MTAA_WAVE_30M",
      nowMs: 1_796_200_000_000,
    });
    expect(waveOrder.totalEscrowCents).toBe(9_600 + 1_500);
    expect(waveOrder.status).toBe("ESCROW_LOCKED");
    expect(waveOrder.doorstepOtp).toMatch(/^\d{4}$/);

    // Invalid OTP rejected, valid OTP transitions to DELIVERED_OTP_VERIFIED, 30-min refund succeeds
    expect(() => confirmDoorstepOtpDelivery(waveOrder, "9999")).toThrow(EscrowDisputeError);
    const delivered = confirmDoorstepOtpDelivery(
      waveOrder,
      waveOrder.doorstepOtp,
      1_796_200_600_000
    );
    expect(delivered.status).toBe("DELIVERED_OTP_VERIFIED");

    // Past 30 min expires
    expect(() =>
      submit30MinPhotoRefundClaim(delivered, {
        reason: "Seal broken",
        photoFilename: "photo.jpg",
        photoSha256: "abc",
        nowMs: 1_796_200_600_000 + 31 * 60_000,
      })
    ).toThrow(/expired/);

    const disputed = submit30MinPhotoRefundClaim(delivered, {
      reason: "Leaking sugar sachet",
      photoFilename: "defect.jpg",
      photoSha256: "deadbeef",
      nowMs: 1_796_200_600_000 + 10 * 60_000,
    });
    expect(disputed.status).toBe("DISPUTE_REFUND_CLAIMED");
  });

  it("navigates USSD *384*746# session cleanly and triggers saved Plus Code quick reorder", () => {
    const s0 = evaluateUssdSessionInput({
      textChain: "",
      address: INITIAL_CONSUMER_ADDRESS,
      locale: "en",
      activeOtp: "4821",
      deniBalanceCents: 12_000,
    });
    expect(s0.prefix).toBe("CON");
    expect(s0.screenText).toContain("6GCRQWH8+2F");

    const s1 = evaluateUssdSessionInput({
      textChain: "1",
      address: INITIAL_CONSUMER_ADDRESS,
      locale: "en",
      activeOtp: "4821",
      deniBalanceCents: 12_000,
    });
    expect(s1.prefix).toBe("CON");
    expect(s1.screenText).toContain("Mtaa Wave 30m");

    const s1Confirm = evaluateUssdSessionInput({
      textChain: "1*1",
      address: INITIAL_CONSUMER_ADDRESS,
      locale: "en",
      activeOtp: "4821",
      deniBalanceCents: 12_000,
    });
    expect(s1Confirm.prefix).toBe("END");
    expect(s1Confirm.triggeredReorder?.deliveryMode).toBe("MTAA_WAVE_30M");
  });

  it("renders multi-duka prices with Non-Binding RRP, locks sub-250 cart, verifies OTP/refund, and toggles EN/SW", () => {
    render(<ConsumerPortalApp />);

    // Verify multi-duka price comparison, Non-Binding RRP label, and ACA provenance badge
    expect(screen.getAllByText(/Non-Binding Recommended Retail Price \(RRP\)/).length).toBeGreaterThan(0);
    expect(screen.getByTestId("provenance-badge-sku-unga-2kg")).toHaveTextContent(
      /ACA 2D Batch Verified/
    );

    // Add 1x Unga 2kg at lowest offer (KES 152.00 < KES 250.00 -> Mtaa Wave locked)
    fireEvent.click(screen.getByTestId("add-offer-sku-unga-2kg-duka-zim-001"));
    fireEvent.click(screen.getByTestId("consumer-tab-checkout"));

    expect(screen.getByTestId("sub250-wave-lock-badge")).toBeInTheDocument();
    expect(screen.getByTestId("mode-express-ev")).toBeDisabled();
    expect(screen.getByTestId("checkout-total-kes")).toHaveTextContent("KES 167.00"); // 152 + 15

    fireEvent.click(screen.getByTestId("place-stk-order-btn"));
    expect(screen.getByTestId("escrow-status-b2c-ord-1001")).toHaveTextContent("ESCROW_LOCKED");

    fireEvent.click(screen.getByTestId("verify-otp-b2c-ord-1001"));
    expect(screen.getByTestId("escrow-status-b2c-ord-1001")).toHaveTextContent(
      "DELIVERED_OTP_VERIFIED"
    );

    fireEvent.change(screen.getByLabelText("Defect reason for b2c-ord-1001"), {
      target: { value: "Damaged flour bag" },
    });
    fireEvent.click(screen.getByTestId("submit-refund-b2c-ord-1001"));
    expect(screen.getByTestId("escrow-status-b2c-ord-1001")).toHaveTextContent(
      "DISPUTE_REFUND_CLAIMED"
    );

    // Test USSD & WhatsApp tab reorder flow
    fireEvent.click(screen.getByTestId("consumer-tab-channels"));
    fireEvent.click(screen.getByTestId("whatsapp-quick-reorder-btn"));
    expect(screen.getByTestId("whatsapp-reorder-confirmed")).toBeInTheDocument();

    // Toggle EN -> SW cleanly
    fireEvent.click(screen.getByTestId("consumer-locale-toggle"));
    expect(screen.getByTestId("consumer-tab-discover")).toHaveTextContent("Linganisha Bei & Uhalali");
  });

  it("contains zero blinking, pulsing, glowing gradients, or AI gimmicks", () => {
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
