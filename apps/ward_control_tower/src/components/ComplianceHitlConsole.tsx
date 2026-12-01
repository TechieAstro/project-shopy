"use client";

import React, { useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import { formatSlaCountdown } from "@/lib/controlTowerStore";
import type {
  ControlTowerState,
  DisputeResolutionState,
  HitlDecisionStatus,
} from "@/lib/types";

interface ComplianceHitlConsoleProps {
  state: ControlTowerState;
  nowMs: number;
  onReviewCreditTicket: (params: {
    ticketId: string;
    disposition: Exclude<HitlDecisionStatus, "PENDING_24H">;
    reviewerId: string;
    rationale: string;
  }) => void;
  onResolveDispute: (params: {
    disputeId: string;
    newState: Exclude<DisputeResolutionState, "OPEN" | "UNDER_REVIEW">;
    reviewerId: string;
    resolutionNote: string;
  }) => void;
  actionError: string | null;
}

export function ComplianceHitlConsole({
  state,
  nowMs,
  onReviewCreditTicket,
  onResolveDispute,
  actionError,
}: ComplianceHitlConsoleProps) {
  const [reviewerId, setReviewerId] = useState("risk-officer-ke-004");
  const [rationaleByTicket, setRationaleByTicket] = useState<Record<string, string>>({});
  const [noteByDispute, setNoteByDispute] = useState<Record<string, string>>({});

  return (
    <div className="space-y-6">
      {actionError && (
        <div
          role="alert"
          className="rounded border border-[#B91C1C] bg-[#FEF2F2] px-4 py-3 text-sm font-semibold text-[#B91C1C]"
        >
          {actionError}
        </div>
      )}

      {/* Reviewer Identity Header */}
      <div className="flex flex-wrap items-center justify-between gap-3 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-4 py-3">
        <div>
          <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
            ODPC Section 35 Closed-Loop Inventory Credit HITL Queue
          </h2>
          <p className="text-xs text-[#475569]">
            Exact TreeSHAP attributions (EN/SW), zero personal contact features, 24h review SLA
          </p>
        </div>
        <div className="flex items-center gap-2">
          <label className="text-xs font-medium text-[#475569]" htmlFor="hitl-reviewer-id">
            Reviewer ID
          </label>
          <input
            id="hitl-reviewer-id"
            type="text"
            value={reviewerId}
            onChange={(e) => setReviewerId(e.target.value)}
            className="min-h-[38px] rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 font-mono text-xs text-[#0F172A]"
          />
        </div>
      </div>

      {/* Credit HITL Cards */}
      <div className="space-y-4">
        {state.hitlQueue.map((ticket) => {
          const shapSum = ticket.shapFactors.reduce((acc, f) => acc + f.shapLogOdds, 0);
          const maxAbs = Math.max(
            0.25,
            ...ticket.shapFactors.map((f) => Math.abs(f.shapLogOdds))
          );
          const rationale = rationaleByTicket[ticket.ticketId] ?? "";

          return (
            <section
              key={ticket.ticketId}
              data-testid={`hitl-card-${ticket.ticketId}`}
              className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4"
            >
              <div className="flex flex-wrap items-start justify-between gap-3 border-b border-[#CBD5E1] pb-3">
                <div>
                  <div className="flex flex-wrap items-center gap-2">
                    <span className="font-mono text-sm font-bold text-[#0F172A]">
                      {ticket.ticketId}
                    </span>
                    <span className="text-sm font-semibold text-[#0F172A]">
                      {ticket.dukaName}
                    </span>
                    <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2 py-0.5 text-[11px] font-semibold text-[#0F172A]">
                      0 KES Cash • Producer B2B Settlement Only
                    </span>
                  </div>
                  <p className="mt-1 text-xs text-[#475569]">
                    Linked B2B: {ticket.linkedB2bOrderId} • 14d COGS:{" "}
                    <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                      {formatKesCents(ticket.verified14dCogsCents)}
                    </span>{" "}
                    • Requested:{" "}
                    <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                      {formatKesCents(ticket.requestedPrincipalCents)}
                    </span>{" "}
                    • Recommended Cap ({(ticket.capBps / 100).toFixed(0)}%):{" "}
                    <span className="shopy-tabular font-semibold tabular-nums text-[#1E3A8A]">
                      {formatKesCents(ticket.recommendedCeilingCents)}
                    </span>
                  </p>
                </div>

                <div className="flex flex-col items-end gap-1">
                  <span
                    data-testid={`hitl-status-${ticket.ticketId}`}
                    className={
                      ticket.status === "PENDING_24H"
                        ? "rounded bg-[#FFFBEB] px-2.5 py-0.5 text-xs font-bold text-[#92400E]"
                        : "rounded bg-[#ECFDF5] px-2.5 py-0.5 text-xs font-bold text-[#047857]"
                    }
                  >
                    {ticket.status}
                  </span>
                  <span className="shopy-tabular text-xs font-medium tabular-nums text-[#475569]">
                    {formatSlaCountdown(ticket.slaDeadlineMs, nowMs)}
                  </span>
                </div>
              </div>

              {/* Bilingual ODPC Sec 35 Explanations */}
              <div className="mt-3 grid grid-cols-1 gap-2 rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3 text-xs md:grid-cols-2">
                <div>
                  <span className="font-bold uppercase text-[#0F172A]">English Explanation:</span>
                  <p className="mt-1 text-[#0F172A]">{ticket.summaryEn}</p>
                </div>
                <div>
                  <span className="font-bold uppercase text-[#1E3A8A]">Maelezo ya Kiswahili:</span>
                  <p className="mt-1 text-[#0F172A]">{ticket.summarySw}</p>
                </div>
              </div>

              {/* Exact TreeSHAP Feature Attribution Bars */}
              <div className="mt-3 space-y-2">
                <div className="flex flex-wrap items-center justify-between text-xs text-[#475569]">
                  <span className="font-semibold uppercase text-[#0F172A]">
                    TreeSHAP Attributions (Predicted PD: {ticket.predictedPdPct.toFixed(1)}%)
                  </span>
                  <span className="shopy-tabular font-mono tabular-nums">
                    base ({ticket.baseLogOdds.toFixed(2)}) + &Sigma;&phi; ({shapSum.toFixed(2)}) ={" "}
                    {ticket.predictedLogOdds.toFixed(2)} log-odds
                  </span>
                </div>

                <div className="space-y-1.5">
                  {ticket.shapFactors.map((f) => {
                    const widthPct = Math.min(100, Math.round((Math.abs(f.shapLogOdds) / maxAbs) * 100));
                    const isRiskIncreasing = f.shapLogOdds >= 0;
                    return (
                      <div
                        key={f.code}
                        className="grid grid-cols-1 items-center gap-2 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-3 py-2 text-xs md:grid-cols-12"
                      >
                        <div className="md:col-span-5">
                          <span className="font-mono font-bold text-[#0F172A]">{f.code}</span>
                          <p className="text-[11px] text-[#475569]">{f.reasonEn}</p>
                          <p className="text-[11px] text-[#1E3A8A]">{f.reasonSw}</p>
                        </div>
                        <div className="md:col-span-5">
                          <div className="h-2.5 w-full overflow-hidden rounded bg-[#F1F5F9]">
                            <div
                              className={isRiskIncreasing ? "h-full bg-[#B91C1C]" : "h-full bg-[#047857]"}
                              style={{ width: `${widthPct}%` }}
                            />
                          </div>
                        </div>
                        <div
                          className={
                            isRiskIncreasing
                              ? "shopy-tabular text-right font-mono font-bold tabular-nums text-[#B91C1C] md:col-span-2"
                              : "shopy-tabular text-right font-mono font-bold tabular-nums text-[#047857] md:col-span-2"
                          }
                        >
                          {f.shapLogOdds >= 0 ? `+${f.shapLogOdds.toFixed(2)}` : f.shapLogOdds.toFixed(2)}
                        </div>
                      </div>
                    );
                  })}
                </div>
              </div>

              {/* Human Sign-Off Form */}
              {ticket.status === "PENDING_24H" ? (
                <div className="mt-3 flex flex-wrap items-center gap-2 border-t border-[#CBD5E1] pt-3">
                  <input
                    type="text"
                    aria-label={`Review rationale for ${ticket.ticketId}`}
                    value={rationale}
                    onChange={(e) =>
                      setRationaleByTicket((prev) => ({
                        ...prev,
                        [ticket.ticketId]: e.target.value,
                      }))
                    }
                    placeholder="Enter mandatory ODPC Sec 35 reviewer rationale..."
                    className="min-h-[42px] flex-1 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-xs text-[#0F172A]"
                  />
                  <button
                    type="button"
                    data-testid={`approve-hitl-${ticket.ticketId}`}
                    onClick={() =>
                      onReviewCreditTicket({
                        ticketId: ticket.ticketId,
                        disposition: "APPROVED",
                        reviewerId,
                        rationale,
                      })
                    }
                    className="min-h-[42px] rounded bg-[#047857] px-3 text-xs font-semibold text-[#FFFFFF]"
                  >
                    Approve Closed-Loop Limit
                  </button>
                  <button
                    type="button"
                    data-testid={`override-hitl-${ticket.ticketId}`}
                    onClick={() =>
                      onReviewCreditTicket({
                        ticketId: ticket.ticketId,
                        disposition: "OVERRIDDEN",
                        reviewerId,
                        rationale,
                      })
                    }
                    className="min-h-[42px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF]"
                  >
                    Override with Guardrails
                  </button>
                  <button
                    type="button"
                    data-testid={`uphold-hitl-${ticket.ticketId}`}
                    onClick={() =>
                      onReviewCreditTicket({
                        ticketId: ticket.ticketId,
                        disposition: "UPHELD",
                        reviewerId,
                        rationale,
                      })
                    }
                    className="min-h-[42px] rounded bg-[#B91C1C] px-3 text-xs font-semibold text-[#FFFFFF]"
                  >
                    Uphold Decline / Cap
                  </button>
                </div>
              ) : (
                <div className="mt-3 rounded border border-[#CBD5E1] bg-[#ECFDF5] px-3 py-2 text-xs text-[#047857]">
                  Reviewed by <strong>{ticket.reviewerId}</strong> ({ticket.status}):{" "}
                  {ticket.reviewerRationale}
                </div>
              )}
            </section>
          );
        })}
      </div>

      {/* Tripartite Escrow Dispute Resolution & Encrypted Edge CCTV Clip Review */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 border-b border-[#CBD5E1] pb-2">
          <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
            Tripartite Escrow Dispute & Encrypted Edge Clip Console
          </h2>
          <p className="text-xs text-[#475569]">
            30-min refund window • Doorstep 4-digit OTP + delivery photo • Sealed SHOPYEC1 edge clip
            with zero facial recognition
          </p>
        </div>

        <div className="space-y-3">
          {state.disputes.map((d) => {
            const note = noteByDispute[d.disputeId] ?? "";
            return (
              <div
                key={d.disputeId}
                data-testid={`dispute-card-${d.disputeId}`}
                className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3"
              >
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div className="flex flex-wrap items-center gap-2">
                    <span className="font-mono text-sm font-bold text-[#0F172A]">
                      {d.disputeId}
                    </span>
                    <span className="text-sm font-semibold text-[#0F172A]">
                      Order {d.orderId} ({d.dukaName})
                    </span>
                    <span className="shopy-tabular rounded bg-[#FFFFFF] border border-[#CBD5E1] px-2 py-0.5 text-xs font-bold tabular-nums text-[#0F172A]">
                      Escrow Lock: {formatKesCents(d.escrowLockedCents)}
                    </span>
                  </div>
                  <span
                    data-testid={`dispute-status-${d.disputeId}`}
                    className={
                      d.state === "OPEN"
                        ? "rounded bg-[#FFFBEB] px-2.5 py-0.5 text-xs font-bold text-[#92400E]"
                        : d.state === "REFUND_APPROVED"
                        ? "rounded bg-[#ECFDF5] px-2.5 py-0.5 text-xs font-bold text-[#047857]"
                        : "rounded bg-[#FEF2F2] px-2.5 py-0.5 text-xs font-bold text-[#B91C1C]"
                    }
                  >
                    {d.state}
                  </span>
                </div>

                <div className="mt-2 grid grid-cols-1 gap-2 text-xs sm:grid-cols-3">
                  <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-2">
                    <span className="font-semibold text-[#475569]">Doorstep OTP & Photo</span>
                    <p className="mt-0.5 font-mono text-[#0F172A]">
                      OTP Verified: {d.doorstepOtpVerified ? "YES" : "NO"} • Photo SHA-256:{" "}
                      {d.deliveryPhotoSha256Short}
                    </p>
                  </div>
                  <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-2">
                    <span className="font-semibold text-[#475569]">
                      Encrypted 10s Pro Anchor Clip
                    </span>
                    <p className="mt-0.5 font-mono text-[#0F172A]">
                      Manifest: {d.edgeClipManifestHashShort ?? "N/A"} • Retention Freeze:{" "}
                      {d.edgeClipRetentionDays ?? 14}d
                    </p>
                  </div>
                  <div className="rounded border border-[#CBD5E1] bg-[#ECFDF5] p-2 text-[#047857]">
                    <span className="font-semibold">ODPC Nov 2025 Compliance</span>
                    <p className="mt-0.5 font-semibold">
                      {d.edgeClipBiometricDisabled
                        ? "Zero Biometric / Zero Facial Recognition Verified"
                        : "BIOMETRIC CHECK FAILED"}
                    </p>
                  </div>
                </div>

                {d.state === "OPEN" || d.state === "UNDER_REVIEW" ? (
                  <div className="mt-3 flex flex-wrap items-center gap-2 border-t border-[#CBD5E1] pt-2.5">
                    <input
                      type="text"
                      aria-label={`Dispute note for ${d.disputeId}`}
                      value={note}
                      onChange={(e) =>
                        setNoteByDispute((prev) => ({
                          ...prev,
                          [d.disputeId]: e.target.value,
                        }))
                      }
                      placeholder="Enter escrow resolution audit note..."
                      className="min-h-[40px] flex-1 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2.5 text-xs text-[#0F172A]"
                    />
                    <button
                      type="button"
                      data-testid={`refund-dispute-${d.disputeId}`}
                      onClick={() =>
                        onResolveDispute({
                          disputeId: d.disputeId,
                          newState: "REFUND_APPROVED",
                          reviewerId,
                          resolutionNote: note,
                        })
                      }
                      className="min-h-[40px] rounded bg-[#047857] px-3 text-xs font-semibold text-[#FFFFFF]"
                    >
                      Approve M-PESA Refund Reversal
                    </button>
                    <button
                      type="button"
                      data-testid={`reject-dispute-${d.disputeId}`}
                      onClick={() =>
                        onResolveDispute({
                          disputeId: d.disputeId,
                          newState: "REJECTED",
                          reviewerId,
                          resolutionNote: note,
                        })
                      }
                      className="min-h-[40px] rounded bg-[#B91C1C] px-3 text-xs font-semibold text-[#FFFFFF]"
                    >
                      Reject Claim (Settle Merchant)
                    </button>
                  </div>
                ) : (
                  <div className="mt-2 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-3 py-2 text-xs text-[#0F172A]">
                    Resolved by <strong>{d.resolvedBy}</strong>: {d.resolutionNote}
                  </div>
                )}
              </div>
            );
          })}
        </div>
      </section>
    </div>
  );
}
