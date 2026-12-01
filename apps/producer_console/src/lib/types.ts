import type { KesCents } from "@shopy/ui-kit";

export type SupplyTrack = "DIRECT_FACTORY_GATE" | "AUTHORIZED_DISTRIBUTOR_API";

export interface WholesaleTier {
  minPacks: number;
  packWholesaleCents: KesCents;
}

export interface ProducerSkuItem {
  skuId: string;
  gtin: string;
  name: string;
  supplyTrack: SupplyTrack;
  distributorPartnerId: string | null;
  distributorTerritory: string | null;
  isBulkParent: boolean;
  kadogoChildLabel: string | null;
  conversionFactor: number;
  baseWholesalePackCents: KesCents;
  wholesaleTiers: WholesaleTier[];
  nonBindingRrpUnitCents: KesCents; // Strictly non-binding per CAK Sec 21(4)
  kebsPermitCode: string;
}

export interface WardDemandTelemetryRow {
  wardName: string;
  skuId: string;
  skuName: string;
  aggregatedUnitsSold7d: number; // Strictly anonymized aggregate volume; zero duka retail prices
  activeStockingDukas: number;
  stockoutRisk48hPct: number;
  stockoutRisk72hPct: number;
  recommendedWardSafetyUnits: number;
  demandRegime: "SMOOTH" | "ERRATIC" | "INTERMITTENT" | "LUMPY";
}

export interface ProvenanceBatchLog {
  batchCode: string;
  skuId: string;
  skuName: string;
  manufacturedDate: string;
  expiryDate: string;
  supplyTrack: SupplyTrack;
  qrHandshakeStatus: "CONFIRMED_AT_DUKA" | "DISPATCHED_IN_TRANSIT" | "DEPOT_VERIFIED";
  acaCounterfeitAlerts: number;
  packsInBatch: number;
}

export interface ProducerB2bSettlementRow {
  settlementId: string;
  b2bOrderId: string;
  fundingSource: "CLOSED_LOOP_INVENTORY_CREDIT" | "DIRECT_MPESA_B2B";
  supplyTrack: SupplyTrack;
  distributorOrDepotName: string;
  paybillShortcode: string;
  darajaTxRef: string;
  grossInvoiceCents: KesCents;
  platformFeeCents: KesCents;
  netProducerPayoutCents: KesCents;
  settlementWindow: "T+1" | "T+0";
  status: "SETTLED" | "SCHEDULED_T1";
  settledAtIso: string;
}

export interface DualTrackOrderRequest {
  orderId: string;
  skuId: string;
  skuName: string;
  packs: number;
  wholesaleCents: KesCents;
  supplyTrack: SupplyTrack;
  targetFulfillmentNode: string;
  status: "QUEUED_DISPATCH" | "ROUTED_TRACK_A_DEPOT" | "ROUTED_TRACK_B_DISTRIBUTOR";
}

export interface ProducerConsoleState {
  producerName: string;
  kraPin: string;
  settlementPaybill: string;
  skus: ProducerSkuItem[];
  wardTelemetry: WardDemandTelemetryRow[];
  provenanceLogs: ProvenanceBatchLog[];
  settlements: ProducerB2bSettlementRow[];
  pendingOrders: DualTrackOrderRequest[];
}
