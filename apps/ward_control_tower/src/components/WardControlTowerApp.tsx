"use client";

import React, { useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import {
  ControlTowerConstraintError,
  applyDisputeResolution,
  applyHitlCreditDecision,
  applyManualWaveDispatch,
  getRiderBatterySeverity,
} from "@/lib/controlTowerStore";
import { BASE_NOW_MS, createInitialControlTowerState } from "@/lib/seedData";
import type { ControlTowerState } from "@/lib/types";
import { ComplianceHitlConsole } from "./ComplianceHitlConsole";
import { WardDispatchPanel } from "./WardDispatchPanel";

type TowerTab = "dispatch" | "compliance" | "audit";

interface WardControlTowerAppProps {
  initialState?: ControlTowerState;
  nowMs?: number;
}

export function WardControlTowerApp({
  initialState,
  nowMs = BASE_NOW_MS,
}: WardControlTowerAppProps) {
  const [state, setState] = useState<ControlTowerState>(() =>
    initialState ? structuredClone(initialState) : createInitialControlTowerState(nowMs)
  );
  const [activeTab, setActiveTab] = useState<TowerTab>("dispatch");
  const [actionError, setActionError] = useState<string | null>(null);

  const pendingHitlCount = state.hitlQueue.filter((t) => t.status === "PENDING_24H").length;
  const openDisputesCount = state.disputes.filter(
    (d) => d.state === "OPEN" || d.state === "UNDER_REVIEW"
  ).length;
  const lowBatteryCount = state.riders.filter(
    (r) => getRiderBatterySeverity(r.batterySocPct) === "BREACH"
  ).length;
  const openDisputeLockedCents = state.disputes
    .filter((d) => d.state === "OPEN" || d.state === "UNDER_REVIEW")
    .reduce((acc, d) => acc + d.escrowLockedCents, 0);

  return (
    <div className="min-h-screen bg-[#F8FAFC] text-[#0F172A]">
      {/* Deep Slate Navy Institutional Header Chrome */}
      <header className="border-b border-[#1E293B] bg-[#0F172A] text-[#FFFFFF]">
        <div className="mx-auto flex max-w-7xl flex-wrap items-center justify-between gap-3 px-4 py-3">
          <div>
            <div className="flex items-center gap-2.5">
              <h1 className="text-base font-bold tracking-tight">
                SHOPY Ward Command, Logistics & Risk Control Tower
              </h1>
              <span className="rounded bg-[#1E3A8A] px-2 py-0.5 text-[11px] font-semibold">
                Zimmerman Ward Pilot
              </span>
            </div>
            <p className="text-xs text-[#CBD5E1]">
              CVRPTW-SoC Dispatch • Anti-Subsidy KES 250 Gate • ODPC Sec 35 HITL Workbench
            </p>
          </div>
          <span className="rounded border border-[#CBD5E1] bg-[#1E293B] px-3 py-1 text-xs font-semibold text-[#FFFFFF]">
            KENYA DATA RESIDENCY: NAIROBI
          </span>
        </div>

        <nav className="mx-auto flex max-w-7xl gap-1 overflow-x-auto px-4 pb-2">
          <button
            type="button"
            data-testid="tower-tab-dispatch"
            onClick={() => {
              setActionError(null);
              setActiveTab("dispatch");
            }}
            className={
              activeTab === "dispatch"
                ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
            }
          >
            Dispatch & EV Fleet
          </button>
          <button
            type="button"
            data-testid="tower-tab-compliance"
            onClick={() => {
              setActionError(null);
              setActiveTab("compliance");
            }}
            className={
              activeTab === "compliance"
                ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
            }
          >
            ODPC Sec 35 HITL & Disputes ({pendingHitlCount + openDisputesCount})
          </button>
          <button
            type="button"
            data-testid="tower-tab-audit"
            onClick={() => {
              setActionError(null);
              setActiveTab("audit");
            }}
            className={
              activeTab === "audit"
                ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
            }
          >
            Operator Audit Log ({state.auditLog.length})
          </button>
        </nav>
      </header>

      <main className="mx-auto max-w-7xl space-y-4 px-4 py-4">
        {/* Summary KPI Strip */}
        <section className="grid grid-cols-2 gap-3 lg:grid-cols-4">
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">Mapped Dukas / Active Waves</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#0F172A]">
              {state.dukas.length} Dukas • {state.waves.length} Waves
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">EV 18% Reserve Breaches</p>
            <p
              data-testid="kpi-reserve-breaches"
              className={
                lowBatteryCount > 0
                  ? "shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#B91C1C]"
                  : "shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#047857]"
              }
            >
              {lowBatteryCount} Rider(s) Locked
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">Pending 24h Credit HITL</p>
            <p
              data-testid="kpi-pending-hitl"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#B45309]"
            >
              {pendingHitlCount} Applications
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">Escrow Locked in Disputes</p>
            <p
              data-testid="kpi-dispute-escrow"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#1E3A8A]"
            >
              {formatKesCents(openDisputeLockedCents)}
            </p>
          </div>
        </section>

        {activeTab === "dispatch" && (
          <WardDispatchPanel
            state={state}
            nowMs={nowMs}
            actionError={actionError}
            onManualWaveDispatch={(params) => {
              try {
                const updated = applyManualWaveDispatch(state, params);
                setState(updated);
                setActionError(null);
              } catch (err) {
                setActionError(
                  err instanceof ControlTowerConstraintError || err instanceof Error
                    ? err.message
                    : "Dispatch blocked"
                );
              }
            }}
          />
        )}

        {activeTab === "compliance" && (
          <ComplianceHitlConsole
            state={state}
            nowMs={nowMs}
            actionError={actionError}
            onReviewCreditTicket={(params) => {
              try {
                const updated = applyHitlCreditDecision(state, params);
                setState(updated);
                setActionError(null);
              } catch (err) {
                setActionError(err instanceof Error ? err.message : "HITL update failed");
              }
            }}
            onResolveDispute={(params) => {
              try {
                const updated = applyDisputeResolution(state, params);
                setState(updated);
                setActionError(null);
              } catch (err) {
                setActionError(err instanceof Error ? err.message : "Dispute resolution failed");
              }
            }}
          />
        )}

        {activeTab === "audit" && (
          <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
            <h2 className="mb-3 text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Immutable Control Tower Operator Audit Log
            </h2>
            {state.auditLog.length === 0 ? (
              <p className="py-6 text-center text-sm text-[#475569]">
                No operator overrides or reviews logged in current session yet.
              </p>
            ) : (
              <div className="divide-y divide-[#CBD5E1]">
                {state.auditLog.map((entry) => (
                  <div key={entry.auditId} className="py-2.5 text-xs">
                    <div className="flex flex-wrap items-center justify-between gap-2">
                      <span className="font-mono font-bold text-[#1E3A8A]">
                        [{entry.actionType}] {entry.actorId}
                      </span>
                      <span className="font-mono text-[#475569]">{entry.timestampIso}</span>
                    </div>
                    <p className="mt-1 text-[#0F172A]">{entry.summary}</p>
                  </div>
                ))}
              </div>
            )}
          </section>
        )}
      </main>
    </div>
  );
}
