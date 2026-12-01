import { ANTI_SUBSIDY_THRESHOLD_CENTS } from "@shopy/ui-kit";
import type {
  ControlTowerState,
  DisputeResolutionState,
  EvRiderTelemetry,
  HitlDecisionStatus,
  MtaaWaveBatch,
} from "./types";

export const EV_MAX_PAYLOAD_KG = 230;
export const EV_MAX_VOLUME_LITERS = 70;
export const EV_MIN_RETURN_SOC_PCT = 18;
export const EV_LOW_SOC_WARNING_PCT = 25;
export const MTAA_WAVE_MIN_DROPS = 3;

export class ControlTowerConstraintError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "ControlTowerConstraintError";
  }
}

export function getRiderBatterySeverity(socPct: number): "BREACH" | "WARNING" | "HEALTHY" {
  if (socPct < EV_MIN_RETURN_SOC_PCT) return "BREACH";
  if (socPct <= EV_LOW_SOC_WARNING_PCT) return "WARNING";
  return "HEALTHY";
}

export function isWaveEligibleForDispatch(batch: MtaaWaveBatch): {
  eligible: boolean;
  hasSub250Order: boolean;
  reason: string;
} {
  if (batch.orders.length === 0) {
    return { eligible: false, hasSub250Order: false, reason: "Wave batch has zero orders" };
  }
  const hasSub250 = batch.orders.some((o) => o.basketCents < ANTI_SUBSIDY_THRESHOLD_CENTS);
  if (hasSub250 && batch.orders.length < MTAA_WAVE_MIN_DROPS) {
    return {
      eligible: false,
      hasSub250Order: true,
      reason: `Hard Anti-Subsidy Gate: Sub-KES 250.00 orders require >= ${MTAA_WAVE_MIN_DROPS} drops in Mtaa Wave (currently ${batch.orders.length}).`,
    };
  }
  return { eligible: true, hasSub250Order: hasSub250, reason: "Compliant Mtaa Wave compound loop" };
}

export function assertRiderEligibleForDispatch(rider: EvRiderTelemetry): void {
  if (rider.batterySocPct < EV_MIN_RETURN_SOC_PCT) {
    throw new ControlTowerConstraintError(
      `EV Battery Reserve Lock: ${rider.riderName} (${rider.batterySocPct}% SoC) is below ${EV_MIN_RETURN_SOC_PCT}% minimum return-to-swap reserve.`
    );
  }
  if (rider.payloadKg > EV_MAX_PAYLOAD_KG) {
    throw new ControlTowerConstraintError(
      `Payload limit exceeded: ${rider.payloadKg} kg > ${EV_MAX_PAYLOAD_KG} kg max`
    );
  }
  if (rider.volumeLiters > EV_MAX_VOLUME_LITERS) {
    throw new ControlTowerConstraintError(
      `Volume limit exceeded: ${rider.volumeLiters} L > ${EV_MAX_VOLUME_LITERS} L max`
    );
  }
}

export function formatSlaCountdown(slaDeadlineMs: number, nowMs: number): string {
  const diff = slaDeadlineMs - nowMs;
  if (diff <= 0) {
    return "OVERDUE (SLA BREACHED)";
  }
  const totalMins = Math.floor(diff / 60_000);
  const hours = Math.floor(totalMins / 60);
  const mins = totalMins % 60;
  return `${hours}h ${String(mins).padStart(2, "0")}m remaining`;
}

export function applyManualWaveDispatch(
  state: ControlTowerState,
  params: {
    batchId: string;
    riderId: string;
    operatorId: string;
    overrideReason: string;
    nowIso?: string;
  }
): ControlTowerState {
  if (!params.operatorId.trim() || !params.overrideReason.trim()) {
    throw new ControlTowerConstraintError("Operator ID and override rationale are mandatory.");
  }
  const next = structuredClone(state);
  const batch = next.waves.find((w) => w.batchId === params.batchId);
  if (!batch) throw new ControlTowerConstraintError(`Unknown wave batch: ${params.batchId}`);

  const eligibility = isWaveEligibleForDispatch(batch);
  if (!eligibility.eligible) {
    throw new ControlTowerConstraintError(eligibility.reason);
  }

  const rider = next.riders.find((r) => r.riderId === params.riderId);
  if (!rider) throw new ControlTowerConstraintError(`Unknown EV rider: ${params.riderId}`);
  assertRiderEligibleForDispatch(rider);

  batch.assignedRiderId = rider.riderId;
  batch.status = "DISPATCHED";
  batch.overrideReason = params.overrideReason.trim();
  rider.activeBatchId = batch.batchId;

  next.auditLog.unshift({
    auditId: `aud-${next.auditLog.length + 1}`,
    timestampIso: params.nowIso ?? new Date().toISOString(),
    actorId: params.operatorId.trim(),
    actionType: "WAVE_OVERRIDE",
    summary: `Dispatched ${batch.batchId} (${batch.orders.length} drops) to ${rider.riderName} [${rider.batterySocPct}% SoC] — ${batch.overrideReason}`,
  });
  return next;
}

export function applyHitlCreditDecision(
  state: ControlTowerState,
  params: {
    ticketId: string;
    disposition: Exclude<HitlDecisionStatus, "PENDING_24H">;
    reviewerId: string;
    rationale: string;
    nowIso?: string;
  }
): ControlTowerState {
  if (!params.reviewerId.trim() || !params.rationale.trim()) {
    throw new ControlTowerConstraintError("ODPC Section 35 requires reviewerId and written rationale.");
  }
  const next = structuredClone(state);
  const ticket = next.hitlQueue.find((t) => t.ticketId === params.ticketId);
  if (!ticket) throw new ControlTowerConstraintError(`Unknown HITL ticket: ${params.ticketId}`);
  if (ticket.status !== "PENDING_24H") {
    throw new ControlTowerConstraintError(`HITL ticket ${params.ticketId} is already ${ticket.status}`);
  }

  const ts = params.nowIso ?? new Date().toISOString();
  ticket.status = params.disposition;
  ticket.reviewerId = params.reviewerId.trim();
  ticket.reviewerRationale = params.rationale.trim();
  ticket.reviewedAtIso = ts;

  next.auditLog.unshift({
    auditId: `aud-${next.auditLog.length + 1}`,
    timestampIso: ts,
    actorId: params.reviewerId.trim(),
    actionType: "HITL_REVIEW",
    summary: `Credit HITL ${ticket.ticketId} (${ticket.dukaName}) marked ${params.disposition}: ${ticket.reviewerRationale}`,
  });
  return next;
}

export function applyDisputeResolution(
  state: ControlTowerState,
  params: {
    disputeId: string;
    newState: Exclude<DisputeResolutionState, "OPEN" | "UNDER_REVIEW">;
    reviewerId: string;
    resolutionNote: string;
    nowIso?: string;
  }
): ControlTowerState {
  if (!params.reviewerId.trim() || !params.resolutionNote.trim()) {
    throw new ControlTowerConstraintError("Dispute reviewer ID and resolution note are mandatory.");
  }
  const next = structuredClone(state);
  const dispute = next.disputes.find((d) => d.disputeId === params.disputeId);
  if (!dispute) throw new ControlTowerConstraintError(`Unknown dispute: ${params.disputeId}`);
  if (dispute.state === "REFUND_APPROVED" || dispute.state === "REJECTED") {
    throw new ControlTowerConstraintError(`Dispute ${params.disputeId} already finalized.`);
  }

  const ts = params.nowIso ?? new Date().toISOString();
  dispute.state = params.newState;
  dispute.resolvedBy = params.reviewerId.trim();
  dispute.resolutionNote = params.resolutionNote.trim();

  next.auditLog.unshift({
    auditId: `aud-${next.auditLog.length + 1}`,
    timestampIso: ts,
    actorId: params.reviewerId.trim(),
    actionType: "DISPUTE_RESOLUTION",
    summary: `Tripartite dispute ${dispute.disputeId} (${dispute.orderId}) -> ${params.newState}: ${dispute.resolutionNote}`,
  });
  return next;
}
