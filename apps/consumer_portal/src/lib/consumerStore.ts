import { ANTI_SUBSIDY_THRESHOLD_CENTS, type KesCents, assertKesCents } from "@shopy/ui-kit";
import type {
  ConsumerAddress,
  ConsumerBasketItem,
  ConsumerEscrowOrder,
  DeliveryMode,
} from "./types";

export const MTAA_WAVE_FEE_CENTS: KesCents = 1_500; // KES 15.00 pooled EV drop
export const EXPRESS_EV_FEE_CENTS: KesCents = 4_500; // KES 45.00 solo express EV
export const DEFECT_DISPUTE_WINDOW_MS = 30 * 60_000;

export class AntiSubsidyCheckoutError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "AntiSubsidyCheckoutError";
  }
}

export class EscrowDisputeError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "EscrowDisputeError";
  }
}

export function getAllowedDeliveryModes(subtotalCents: KesCents): {
  allowedModes: DeliveryMode[];
  isMtaaWaveLocked: boolean;
} {
  assertKesCents(subtotalCents, "subtotalCents", false);
  if (subtotalCents < ANTI_SUBSIDY_THRESHOLD_CENTS) {
    return { allowedModes: ["MTAA_WAVE_30M"], isMtaaWaveLocked: true };
  }
  return { allowedModes: ["MTAA_WAVE_30M", "EXPRESS_EV"], isMtaaWaveLocked: false };
}

export function computeDeliveryFeeCents(mode: DeliveryMode): KesCents {
  return mode === "EXPRESS_EV" ? EXPRESS_EV_FEE_CENTS : MTAA_WAVE_FEE_CENTS;
}

export function generateDeterministicDoorstepOtp(seedKey: string): string {
  let acc = 1337;
  for (let i = 0; i < seedKey.length; i++) {
    acc = (acc * 31 + seedKey.charCodeAt(i)) % 10_000;
  }
  return String(acc).padStart(4, "0");
}

export function validatePlusCodeAndLandmark(addr: ConsumerAddress): ConsumerAddress {
  const cleanCode = addr.plusCode.trim().toUpperCase();
  const cleanLandmark = addr.landmark.trim();
  const cleanMsisdn = addr.msisdn.trim();
  if (!/^[23456789CFGHJMPQRVWX]{4,8}\+[23456789CFGHJMPQRVWX]{2,3}$/.test(cleanCode)) {
    throw new Error(`Invalid Google Plus Code format: "${addr.plusCode}"`);
  }
  if (!cleanLandmark) {
    throw new Error("Kenyan estate landmark is required for EV rider navigation.");
  }
  if (!/^\+?254[17]\d{8}$/.test(cleanMsisdn)) {
    throw new Error("Valid Kenyan MSISDN (+2547... / +2541...) is required for M-PESA STK Push.");
  }
  return {
    plusCode: cleanCode,
    landmark: cleanLandmark,
    wardName: addr.wardName,
    msisdn: cleanMsisdn.startsWith("+") ? cleanMsisdn : `+${cleanMsisdn}`,
  };
}

export function createEscrowOrder(params: {
  orderSeq: number;
  items: ReadonlyArray<ConsumerBasketItem>;
  address: ConsumerAddress;
  requestedMode: DeliveryMode;
  nowMs?: number;
}): ConsumerEscrowOrder {
  if (params.items.length === 0) {
    throw new Error("Cannot checkout empty basket.");
  }
  const addr = validatePlusCodeAndLandmark(params.address);
  let subtotalCents = 0;
  for (const item of params.items) {
    assertKesCents(item.unitPriceCents, "unitPriceCents", false);
    if (!Number.isSafeInteger(item.quantity) || item.quantity <= 0) {
      throw new Error(`Invalid item quantity ${item.quantity}`);
    }
    subtotalCents += item.unitPriceCents * item.quantity;
  }
  assertKesCents(subtotalCents, "subtotalCents", false);

  const { isMtaaWaveLocked } = getAllowedDeliveryModes(subtotalCents);
  if (isMtaaWaveLocked && params.requestedMode === "EXPRESS_EV") {
    throw new AntiSubsidyCheckoutError(
      "Hard Anti-Subsidy Gate: Baskets below KES 250.00 lock exclusively into Mtaa Wave 30-min pooled dispatch."
    );
  }

  const deliveryFeeCents = computeDeliveryFeeCents(params.requestedMode);
  const totalEscrowCents = subtotalCents + deliveryFeeCents;
  const orderId = `b2c-ord-${1000 + params.orderSeq}`;
  const nowMs = params.nowMs ?? Date.now();

  return {
    orderId,
    msisdn: addr.msisdn,
    deliveryPlusCode: addr.plusCode,
    deliveryLandmark: addr.landmark,
    deliveryMode: params.requestedMode,
    subtotalCents,
    deliveryFeeCents,
    totalEscrowCents,
    doorstepOtp: generateDeterministicDoorstepOtp(`${orderId}-${addr.plusCode}`),
    mpesaCheckoutRef: `WS_CO_${nowMs}_${params.orderSeq}`,
    status: "ESCROW_LOCKED",
    createdAtMs: nowMs,
    deliveredAtMs: null,
    refundReason: null,
    refundPhotoName: null,
    refundPhotoSha256: null,
    items: structuredClone(Array.from(params.items)),
  };
}

export function confirmDoorstepOtpDelivery(
  order: ConsumerEscrowOrder,
  enteredOtp: string,
  deliveredAtMs: number = Date.now()
): ConsumerEscrowOrder {
  if (order.status !== "ESCROW_LOCKED") {
    throw new EscrowDisputeError(`Order ${order.orderId} cannot verify OTP in state ${order.status}`);
  }
  if (enteredOtp.trim() !== order.doorstepOtp) {
    throw new EscrowDisputeError("Invalid 4-digit doorstep OTP.");
  }
  return {
    ...order,
    status: "DELIVERED_OTP_VERIFIED",
    deliveredAtMs,
  };
}

export function submit30MinPhotoRefundClaim(
  order: ConsumerEscrowOrder,
  params: {
    reason: string;
    photoFilename: string;
    photoSha256: string;
    nowMs: number;
  }
): ConsumerEscrowOrder {
  if (order.status !== "DELIVERED_OTP_VERIFIED" || order.deliveredAtMs === null) {
    throw new EscrowDisputeError("Defect refund requires completed OTP delivery first.");
  }
  if (params.nowMs - order.deliveredAtMs > DEFECT_DISPUTE_WINDOW_MS) {
    throw new EscrowDisputeError("30-minute defect dispute window has expired.");
  }
  if (!params.reason.trim() || !params.photoFilename.trim() || !params.photoSha256.trim()) {
    throw new EscrowDisputeError("Defect reason and photo verification evidence are required.");
  }
  return {
    ...order,
    status: "DISPUTE_REFUND_CLAIMED",
    refundReason: params.reason.trim(),
    refundPhotoName: params.photoFilename.trim(),
    refundPhotoSha256: params.photoSha256.trim(),
  };
}
