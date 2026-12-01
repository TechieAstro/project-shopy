"use client";

import React, { useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import { USSD_LAST_BASKET_PRESET, evaluateUssdSessionInput } from "@/lib/ussdEngine";
import type { ConsumerAddress, ConsumerBasketItem, Locale } from "@/lib/types";

interface ChannelsCompanionViewProps {
  locale: Locale;
  address: ConsumerAddress;
  activeOtp: string | null;
  onTriggerQuickReorder: (items: ConsumerBasketItem[], channel: "USSD" | "WHATSAPP") => void;
  onToggleLocale: (next: Locale) => void;
}

export function ChannelsCompanionView({
  locale,
  address,
  activeOtp,
  onTriggerQuickReorder,
  onToggleLocale,
}: ChannelsCompanionViewProps) {
  const [textChain, setTextChain] = useState("");
  const [digitInput, setDigitInput] = useState("");
  const [whatsappConfirmed, setWhatsappConfirmed] = useState(false);

  const response = evaluateUssdSessionInput({
    textChain,
    address,
    locale,
    activeOtp,
    deniBalanceCents: 12_000, // Sample KES 120.00 customer deni balance
  });

  const handleUssdSend = (e: React.FormEvent) => {
    e.preventDefault();
    const cleaned = digitInput.trim();
    if (!cleaned) return;
    const nextChain = textChain === "" ? cleaned : `${textChain}*${cleaned}`;
    const evaluated = evaluateUssdSessionInput({
      textChain: nextChain,
      address,
      locale,
      activeOtp,
      deniBalanceCents: 12_000,
    });
    setTextChain(nextChain);
    setDigitInput("");
    if (evaluated.triggeredReorder) {
      onTriggerQuickReorder(evaluated.triggeredReorder.items, "USSD");
    }
    if (evaluated.newLocale) {
      onToggleLocale(evaluated.newLocale);
    }
  };

  return (
    <div className="grid grid-cols-1 gap-4 lg:grid-cols-2">
      {/* Africa's Talking Low-Bandwidth USSD *384*746# Simulator */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex items-center justify-between border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Africa&apos;s Talking USSD (*384*746#) Channel
            </h2>
            <p className="text-xs text-[#475569]">
              Zero-data session state machine tied to {address.plusCode} ({address.landmark})
            </p>
          </div>
          <button
            type="button"
            data-testid="ussd-reset-btn"
            onClick={() => {
              setTextChain("");
              setDigitInput("");
            }}
            className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 py-1 text-xs font-semibold text-[#0F172A]"
          >
            Redial *384*746#
          </button>
        </div>

        <pre
          data-testid="ussd-screen-output"
          className="min-h-[140px] whitespace-pre-wrap rounded border border-[#0F172A] bg-[#0F172A] p-3 font-mono text-xs text-[#F8FAFC]"
        >
          {`${response.prefix} ${response.screenText}`}
        </pre>

        <form onSubmit={handleUssdSend} className="mt-3 flex gap-2">
          <input
            type="text"
            aria-label="USSD Reply Input"
            value={digitInput}
            onChange={(e) => setDigitInput(e.target.value)}
            placeholder="Enter option (1, 2, 3, 4)"
            className="min-h-[42px] flex-1 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 font-mono text-sm"
          />
          <button
            type="submit"
            data-testid="ussd-send-btn"
            disabled={response.prefix === "END"}
            className="min-h-[42px] rounded bg-[#1E3A8A] px-4 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8] disabled:opacity-45"
          >
            Send USSD Reply
          </button>
        </form>
      </section>

      {/* WhatsApp Business Cloud API Quick-Reorder Companion */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 border-b border-[#CBD5E1] pb-2">
          <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
            WhatsApp Business Cloud Quick-Reorder Companion
          </h2>
          <p className="text-xs text-[#475569]">
            Low-bandwidth interactive card linked to {address.msisdn} • {address.plusCode}
          </p>
        </div>

        <div className="space-y-3 rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3 text-xs">
          <p className="font-semibold text-[#0F172A]">
            SHOPY Verified Catalog Repeat Basket (Sub-KES 250 Mtaa Wave):
          </p>
          <p className="text-[#475569]">
            {USSD_LAST_BASKET_PRESET.quantity}x {USSD_LAST_BASKET_PRESET.productName} from{" "}
            {USSD_LAST_BASKET_PRESET.dukaName} —{" "}
            <strong className="shopy-tabular tabular-nums text-[#0F172A]">
              {formatKesCents(
                USSD_LAST_BASKET_PRESET.unitPriceCents * USSD_LAST_BASKET_PRESET.quantity
              )}
            </strong>{" "}
            (+ KES 15.00 Mtaa Wave)
          </p>
          <button
            type="button"
            data-testid="whatsapp-quick-reorder-btn"
            onClick={() => {
              onTriggerQuickReorder([USSD_LAST_BASKET_PRESET], "WHATSAPP");
              setWhatsappConfirmed(true);
            }}
            className="min-h-[44px] rounded bg-[#047857] px-4 text-xs font-semibold text-[#FFFFFF]"
          >
            Place WhatsApp Mtaa Wave Reorder (KES 111.00)
          </button>
          {whatsappConfirmed && (
            <p
              data-testid="whatsapp-reorder-confirmed"
              className="rounded bg-[#ECFDF5] px-2.5 py-1.5 font-semibold text-[#047857]"
            >
              WhatsApp interactive order placed in Mtaa Wave escrow for {address.plusCode}.
            </p>
          )}
        </div>
      </section>
    </div>
  );
}
