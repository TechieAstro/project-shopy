"use client";

import React, { useState } from "react";
import { ANTI_SUBSIDY_THRESHOLD_CENTS, formatKesCents } from "@shopy/ui-kit";
import { computeDeliveryFeeCents, getAllowedDeliveryModes } from "@/lib/consumerStore";
import type {
  ConsumerAddress,
  ConsumerBasketItem,
  ConsumerEscrowOrder,
  DeliveryMode,
  Locale,
} from "@/lib/types";

interface CheckoutEscrowViewProps {
  locale: Locale;
  address: ConsumerAddress;
  basket: ConsumerBasketItem[];
  orders: ConsumerEscrowOrder[];
  onAdjustItemQty: (skuId: string, dukaId: string, delta: number) => void;
  onPlaceEscrowOrder: (requestedMode: DeliveryMode) => void;
  onVerifyOtpDelivery: (orderId: string, otp: string) => void;
  onSubmitRefundClaim: (params: {
    orderId: string;
    reason: string;
    photoFilename: string;
    photoSha256: string;
  }) => void;
  checkoutError: string | null;
}

export function CheckoutEscrowView({
  locale,
  address,
  basket,
  orders,
  onAdjustItemQty,
  onPlaceEscrowOrder,
  onVerifyOtpDelivery,
  onSubmitRefundClaim,
  checkoutError,
}: CheckoutEscrowViewProps) {
  const sw = locale === "sw";
  const subtotalCents = basket.reduce((acc, i) => acc + i.unitPriceCents * i.quantity, 0);
  const { isMtaaWaveLocked } = getAllowedDeliveryModes(subtotalCents);
  const [selectedMode, setSelectedMode] = useState<DeliveryMode>("MTAA_WAVE_30M");
  const effectiveMode: DeliveryMode = isMtaaWaveLocked ? "MTAA_WAVE_30M" : selectedMode;
  const deliveryFeeCents = basket.length > 0 ? computeDeliveryFeeCents(effectiveMode) : 0;
  const totalPayableCents = subtotalCents + deliveryFeeCents;

  const [otpInputs, setOtpInputs] = useState<Record<string, string>>({});
  const [refundReasonByOrder, setRefundReasonByOrder] = useState<Record<string, string>>({});
  const [refundPhotoByOrder, setRefundPhotoByOrder] = useState<Record<string, string>>({});

  return (
    <div className="space-y-5">
      {checkoutError && (
        <div
          role="alert"
          className="rounded border border-[#B91C1C] bg-[#FEF2F2] px-4 py-3 text-xs font-semibold text-[#B91C1C]"
        >
          {checkoutError}
        </div>
      )}

      {/* Cart & Anti-Subsidy Delivery Gate */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              {sw
                ? "Kikapu cha Ununuzi & M-PESA STK Escrow"
                : "Basket Checkout & M-PESA STK Push Escrow"}
            </h2>
            <p className="text-xs text-[#475569]">
              {address.plusCode} ({address.landmark}) • {address.msisdn}
            </p>
          </div>
          {isMtaaWaveLocked && basket.length > 0 && (
            <span
              data-testid="sub250-wave-lock-badge"
              className="rounded bg-[#FFFBEB] px-2.5 py-1 text-xs font-bold text-[#92400E]"
            >
              {sw
                ? "Chini ya KES 250.00: Mtaa Wave Pekee"
                : "Under KES 250.00: Mtaa Wave Locked"}
            </span>
          )}
        </div>

        {basket.length === 0 ? (
          <p className="py-5 text-center text-sm text-[#475569]">
            {sw ? "Kikapu chako kiko wazi." : "Your shopping basket is currently empty."}
          </p>
        ) : (
          <div className="space-y-3">
            {basket.map((item) => (
              <div
                key={`${item.skuId}-${item.dukaId}`}
                className="flex flex-wrap items-center justify-between gap-2 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 py-2 text-xs"
              >
                <div>
                  <span className="font-bold text-[#0F172A]">{item.productName}</span>
                  <p className="text-[#475569]">
                    {item.dukaName} • {formatKesCents(item.unitPriceCents)}
                  </p>
                </div>
                <div className="flex items-center gap-2">
                  <button
                    type="button"
                    onClick={() => onAdjustItemQty(item.skuId, item.dukaId, -1)}
                    className="min-h-[36px] min-w-[36px] rounded border border-[#CBD5E1] bg-[#FFFFFF] font-bold"
                  >
                    -
                  </button>
                  <span className="shopy-tabular w-6 text-center font-bold tabular-nums">
                    {item.quantity}
                  </span>
                  <button
                    type="button"
                    onClick={() => onAdjustItemQty(item.skuId, item.dukaId, 1)}
                    className="min-h-[36px] min-w-[36px] rounded border border-[#CBD5E1] bg-[#FFFFFF] font-bold"
                  >
                    +
                  </button>
                  <span className="shopy-tabular min-w-[84px] text-right font-bold tabular-nums text-[#0F172A]">
                    {formatKesCents(item.unitPriceCents * item.quantity)}
                  </span>
                </div>
              </div>
            ))}

            {/* Hard Anti-Subsidy Delivery Mode Selector */}
            <div className="grid grid-cols-1 gap-2 sm:grid-cols-2">
              <button
                type="button"
                data-testid="mode-mtaa-wave"
                onClick={() => setSelectedMode("MTAA_WAVE_30M")}
                className={
                  effectiveMode === "MTAA_WAVE_30M"
                    ? "rounded border-2 border-[#1E3A8A] bg-[#F8FAFC] p-3 text-left"
                    : "rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3 text-left"
                }
              >
                <div className="flex items-center justify-between text-xs font-bold text-[#0F172A]">
                  <span>Mtaa Wave 30-Min Pooled Loop</span>
                  <span className="shopy-tabular tabular-nums">KES 15.00</span>
                </div>
                <p className="mt-1 text-[11px] text-[#475569]">
                  {sw
                    ? "Usafirishaji wa pamoja wa mtaa (hadi vituo 3+ ndani ya kilomita 1-2)."
                    : "Zero-subsidy pooled EV batching within 1–2 km estate loop."}
                </p>
              </button>

              <button
                type="button"
                data-testid="mode-express-ev"
                disabled={isMtaaWaveLocked}
                onClick={() => setSelectedMode("EXPRESS_EV")}
                className={
                  effectiveMode === "EXPRESS_EV"
                    ? "rounded border-2 border-[#1E3A8A] bg-[#F8FAFC] p-3 text-left"
                    : "rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3 text-left disabled:bg-[#F1F5F9] disabled:opacity-55"
                }
              >
                <div className="flex items-center justify-between text-xs font-bold text-[#0F172A]">
                  <span>Express EV Point-to-Point</span>
                  <span className="shopy-tabular tabular-nums">KES 45.00</span>
                </div>
                <p className="mt-1 text-[11px] text-[#475569]">
                  {isMtaaWaveLocked
                    ? `Locked: Basket must reach ${formatKesCents(ANTI_SUBSIDY_THRESHOLD_CENTS)} for solo express.`
                    : "Unlocked (Basket >= KES 250.00): Direct EV rider dispatch."}
                </p>
              </button>
            </div>

            <div className="flex flex-wrap items-center justify-between gap-3 border-t border-[#CBD5E1] pt-3">
              <div className="space-y-0.5 text-xs">
                <p className="text-[#475569]">
                  Subtotal:{" "}
                  <strong className="shopy-tabular tabular-nums text-[#0F172A]">
                    {formatKesCents(subtotalCents)}
                  </strong>{" "}
                  + Delivery:{" "}
                  <strong className="shopy-tabular tabular-nums text-[#0F172A]">
                    {formatKesCents(deliveryFeeCents)}
                  </strong>
                </p>
                <p
                  data-testid="checkout-total-kes"
                  className="shopy-tabular text-lg font-bold tabular-nums text-[#0F172A]"
                >
                  Total M-PESA Escrow: {formatKesCents(totalPayableCents)}
                </p>
              </div>
              <button
                type="button"
                data-testid="place-stk-order-btn"
                onClick={() => onPlaceEscrowOrder(effectiveMode)}
                className="min-h-[48px] rounded bg-[#047857] px-4 text-sm font-semibold text-[#FFFFFF] hover:opacity-95"
              >
                {sw ? "Lipa kwa M-PESA STK Push" : "Lock Escrow via M-PESA STK Push"}
              </button>
            </div>
          </div>
        )}
      </section>

      {/* Active Orders: 4-Digit Doorstep OTP & 30-Min Photo-Verified Refund */}
      {orders.length > 0 && (
        <section className="space-y-3 rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
          <h3 className="border-b border-[#CBD5E1] pb-2 text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
            {sw
              ? "Maagizo Yako, Namba ya Siri (OTP) & Malalamiko ya Dakika 30"
              : "Active Escrow Orders, 4-Digit Doorstep OTP & 30-Min Defect Refund"}
          </h3>

          {orders.map((ord) => (
            <div
              key={ord.orderId}
              data-testid={`escrow-order-${ord.orderId}`}
              className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3 text-xs"
            >
              <div className="flex flex-wrap items-center justify-between gap-2">
                <div>
                  <span className="font-mono font-bold text-[#0F172A]">{ord.orderId}</span> •{" "}
                  <span className="font-semibold text-[#1E3A8A]">{ord.deliveryMode}</span> •{" "}
                  <span className="shopy-tabular font-bold tabular-nums text-[#0F172A]">
                    {formatKesCents(ord.totalEscrowCents)}
                  </span>
                </div>
                <span
                  data-testid={`escrow-status-${ord.orderId}`}
                  className="rounded bg-[#ECFDF5] px-2 py-0.5 font-bold text-[#047857]"
                >
                  {ord.status}
                </span>
              </div>

              <div className="mt-2 flex flex-wrap items-center justify-between gap-2 rounded border border-[#CBD5E1] bg-[#FFFFFF] p-2.5">
                <div>
                  <span className="text-[#475569]">Doorstep Release OTP: </span>
                  <strong
                    data-testid={`order-otp-${ord.orderId}`}
                    className="shopy-tabular font-mono text-sm tabular-nums text-[#0F172A]"
                  >
                    {ord.doorstepOtp}
                  </strong>
                  <span className="ml-2 text-[#475569]">
                    ({ord.deliveryPlusCode} • {ord.deliveryLandmark})
                  </span>
                </div>

                {ord.status === "ESCROW_LOCKED" && (
                  <div className="flex items-center gap-2">
                    <input
                      type="text"
                      aria-label={`Confirm OTP for ${ord.orderId}`}
                      value={otpInputs[ord.orderId] ?? ord.doorstepOtp}
                      onChange={(e) =>
                        setOtpInputs((prev) => ({ ...prev, [ord.orderId]: e.target.value }))
                      }
                      className="min-h-[36px] w-24 rounded border border-[#CBD5E1] px-2 font-mono text-xs tabular-nums"
                    />
                    <button
                      type="button"
                      data-testid={`verify-otp-${ord.orderId}`}
                      onClick={() =>
                        onVerifyOtpDelivery(ord.orderId, otpInputs[ord.orderId] ?? ord.doorstepOtp)
                      }
                      className="min-h-[36px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF]"
                    >
                      Verify OTP Handover
                    </button>
                  </div>
                )}
              </div>

              {ord.status === "DELIVERED_OTP_VERIFIED" && (
                <div className="mt-2 flex flex-wrap items-center gap-2 border-t border-[#CBD5E1] pt-2">
                  <input
                    type="text"
                    aria-label={`Defect reason for ${ord.orderId}`}
                    value={refundReasonByOrder[ord.orderId] ?? ""}
                    onChange={(e) =>
                      setRefundReasonByOrder((prev) => ({ ...prev, [ord.orderId]: e.target.value }))
                    }
                    placeholder="30-min refund reason (e.g. Torn pouch seal)"
                    className="min-h-[36px] flex-1 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2 text-xs"
                  />
                  <input
                    type="text"
                    aria-label={`Evidence photo for ${ord.orderId}`}
                    value={refundPhotoByOrder[ord.orderId] ?? "defect_photo_proof.jpg"}
                    onChange={(e) =>
                      setRefundPhotoByOrder((prev) => ({ ...prev, [ord.orderId]: e.target.value }))
                    }
                    className="min-h-[36px] w-44 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2 font-mono text-xs"
                  />
                  <button
                    type="button"
                    data-testid={`submit-refund-${ord.orderId}`}
                    onClick={() =>
                      onSubmitRefundClaim({
                        orderId: ord.orderId,
                        reason: refundReasonByOrder[ord.orderId] ?? "",
                        photoFilename: refundPhotoByOrder[ord.orderId] ?? "defect_photo_proof.jpg",
                        photoSha256: "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
                      })
                    }
                    className="min-h-[36px] rounded bg-[#B91C1C] px-3 text-xs font-semibold text-[#FFFFFF]"
                  >
                    File 30-Min Photo Refund Claim
                  </button>
                </div>
              )}

              {ord.status === "DISPUTE_REFUND_CLAIMED" && (
                <p className="mt-2 font-medium text-[#B91C1C]">
                  Escrow Reversal Dispute Filed: {ord.refundReason} ({ord.refundPhotoName})
                </p>
              )}
            </div>
          ))}
        </section>
      )}
    </div>
  );
}
