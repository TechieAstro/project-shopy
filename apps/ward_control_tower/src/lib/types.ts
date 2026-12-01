import type { KesCents } from "@shopy/ui-kit";

export type RiderOemType = "SPIRO_SWAP" | "ROAM_DUAL";

export type WaveBatchStatus = "FORMING" | "READY_MTAA_WAVE" | "DISPATCHED" | "SOLO_BLOCKED";

export type HitlDecisionStatus = "PENDING_24H" | "APPROVED" | "OVERRIDDEN" | "UPHELD";

export type DisputeResolutionState = "OPEN" | "UNDER_REVIEW" | "REFUND_APPROVED" | "REJECTED";

export interface WardDukaNode {
  dukaId: string;
  name: string;
  plusCode: string;
  zoneLabel: string;
  gridX: number; // [0..100] Zimmerman 1.9 km^2 sector X%
  gridY: number; // [0..100] Zimmerman 1.9 km^2 sector Y%
  slaScorePct: number;
  isProAnchor: boolean;
  activeQueueOrders: number;
}

export interface SwapStationNode {
  stationId: string;
  name: string;
  oemSupported: RiderOemType;
  plusCode: string;
  gridX: number;
  gridY: number;
  chargedPacksAvailable: number;
}

export interface EvRiderTelemetry {
  riderId: string;
  riderName: string;
  oemType: RiderOemType;
  batterySocPct: number; // <= 18% triggers return-to-swap reserve lock
  payloadKg: number; // Max 230 kg
  volumeLiters: number; // Max 70 L
  gridX: number;
  gridY: number;
  activeBatchId: string | null;
  lastHeartbeatIso: string;
}

export interface WaveOrderSummary {
  orderId: string;
  dukaId: string;
  consumerPlusCode: string;
  basketCents: KesCents;
  soloBlockedSub250: boolean;
}

export interface MtaaWaveBatch {
  batchId: string;
  zoneName: string;
  windowEndsAtMs: number;
  geofenceRadiusMeters: number;
  assignedRiderId: string | null;
  status: WaveBatchStatus;
  orders: WaveOrderSummary[];
  overrideReason: string | null;
}

export interface TreeShapFactor {
  feature: string;
  code: string;
  shapLogOdds: number;
  reasonEn: string;
  reasonSw: string;
}

export interface CreditHitlApplication {
  ticketId: string;
  dukaId: string;
  dukaName: string;
  linkedB2bOrderId: string;
  verified14dCogsCents: KesCents;
  requestedPrincipalCents: KesCents;
  recommendedCeilingCents: KesCents;
  capBps: number;
  cashDisbursementCents: 0;
  predictedPdPct: number;
  baseLogOdds: number;
  predictedLogOdds: number;
  shapFactors: TreeShapFactor[];
  summaryEn: string;
  summarySw: string;
  createdAtMs: number;
  slaDeadlineMs: number;
  status: HitlDecisionStatus;
  reviewerId: string | null;
  reviewerRationale: string | null;
  reviewedAtIso: string | null;
}

export interface TripartiteDisputeTicket {
  disputeId: string;
  orderId: string;
  dukaName: string;
  consumerPlusCode: string;
  escrowLockedCents: KesCents;
  reasonCode: string;
  doorstepOtpVerified: boolean;
  deliveryPhotoSha256Short: string;
  hasProAnchorEdgeClip: boolean;
  edgeClipManifestHashShort: string | null;
  edgeClipRetentionDays: number | null;
  edgeClipBiometricDisabled: boolean;
  openedWithin30MinWindow: boolean;
  state: DisputeResolutionState;
  resolutionNote: string | null;
  resolvedBy: string | null;
}

export interface ControlTowerAuditEntry {
  auditId: string;
  timestampIso: string;
  actorId: string;
  actionType: "WAVE_OVERRIDE" | "HITL_REVIEW" | "DISPUTE_RESOLUTION";
  summary: string;
}

export interface ControlTowerState {
  dukas: WardDukaNode[];
  swapStations: SwapStationNode[];
  riders: EvRiderTelemetry[];
  waves: MtaaWaveBatch[];
  hitlQueue: CreditHitlApplication[];
  disputes: TripartiteDisputeTicket[];
  auditLog: ControlTowerAuditEntry[];
}
