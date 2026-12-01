import type { KesCents } from "@shopy/ui-kit";

export type Locale = "en" | "sw";

export type DeliveryMode = "MTAA_WAVE_30M" | "EXPRESS_EV";

export type EscrowOrderStatus =
  | "ESCROW_LOCKED"
  | "DELIVERED_OTP_VERIFIED"
  | "DISPUTE_REFUND_CLAIMED"
  | "REFUND_REVERSED_TO_MPESA";

export interface ConsumerAddress {
  plusCode: string;
  landmark: string;
  wardName: string;
  msisdn: string;
}

export interface DukaOffer {
  dukaId: string;
  dukaName: string;
  dukaPlusCode: string;
  distanceMeters: number; // Strictly <= 2000m geofence per CAK Sec 21(4) Pillar 2
  fulfillmentSlaPct: number;
  priceCents: KesCents;
  availableUnits: number;
}

export interface CatalogProductListing {
  skuId: string;
  gtin: string;
  name: string;
  nameSw: string;
  packMeasure: string;
  nonBindingRrpCents: KesCents;
  batchCode: string;
  kebsPermit: string;
  acaProvenanceVerified: boolean;
  expiryDate: string;
  offers: DukaOffer[];
}

export interface ConsumerBasketItem {
  skuId: string;
  productName: string;
  dukaId: string;
  dukaName: string;
  unitPriceCents: KesCents;
  quantity: number;
}

export interface ConsumerEscrowOrder {
  orderId: string;
  msisdn: string;
  deliveryPlusCode: string;
  deliveryLandmark: string;
  deliveryMode: DeliveryMode;
  subtotalCents: KesCents;
  deliveryFeeCents: KesCents;
  totalEscrowCents: KesCents;
  doorstepOtp: string;
  mpesaCheckoutRef: string;
  status: EscrowOrderStatus;
  createdAtMs: number;
  deliveredAtMs: number | null;
  refundReason: string | null;
  refundPhotoName: string | null;
  refundPhotoSha256: string | null;
  items: ConsumerBasketItem[];
}
