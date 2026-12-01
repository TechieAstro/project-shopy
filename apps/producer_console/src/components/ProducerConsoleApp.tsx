"use client";

import React, { useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import {
  ProducerCakViolationError,
  reconcileB2bSettlementTotals,
  routeDualTrackB2bOrder,
  switchSkuSupplyTrack,
  updateProducerSkuPricing,
} from "@/lib/producerStore";
import { createInitialProducerConsoleState } from "@/lib/seedData";
import type { ProducerConsoleState } from "@/lib/types";
import { CatalogSupplyView } from "./CatalogSupplyView";
import { TelemetrySettlementView } from "./TelemetrySettlementView";

type ProducerTab = "catalog" | "telemetry";

interface ProducerConsoleAppProps {
  initialState?: ProducerConsoleState;
}

export function ProducerConsoleApp({ initialState }: ProducerConsoleAppProps) {
  const [state, setState] = useState<ProducerConsoleState>(() =>
    initialState ? structuredClone(initialState) : createInitialProducerConsoleState()
  );
  const [activeTab, setActiveTab] = useState<ProducerTab>("catalog");
  const [actionError, setActionError] = useState<string | null>(null);

  const rec = reconcileB2bSettlementTotals(state);
  const total7dVolume = state.wardTelemetry.reduce((acc, r) => acc + r.aggregatedUnitsSold7d, 0);

  return (
    <div className="min-h-screen bg-[#F8FAFC] text-[#0F172A]">
      <header className="border-b border-[#1E293B] bg-[#0F172A] text-[#FFFFFF]">
        <div className="mx-auto flex max-w-7xl flex-wrap items-center justify-between gap-3 px-4 py-3">
          <div>
            <div className="flex items-center gap-2.5">
              <h1 className="text-base font-bold tracking-tight">
                SHOPY Producer Supply & Ward Telemetry Console
              </h1>
              <span className="rounded bg-[#1E3A8A] px-2 py-0.5 text-[11px] font-semibold">
                {state.producerName}
              </span>
            </div>
            <p className="text-xs text-[#CBD5E1]">
              KRA PIN {state.kraPin} • Settlement Paybill {state.settlementPaybill} • Dual-Track
              Supply
            </p>
          </div>
          <span className="rounded border border-[#CBD5E1] bg-[#1E293B] px-3 py-1 text-xs font-semibold text-[#FFFFFF]">
            CAK SEC 21(4) ISOLATED
          </span>
        </div>

        <nav className="mx-auto flex max-w-7xl gap-1 overflow-x-auto px-4 pb-2">
          <button
            type="button"
            data-testid="producer-tab-catalog"
            onClick={() => setActiveTab("catalog")}
            className={
              activeTab === "catalog"
                ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
            }
          >
            Dual-Track Catalog & Orders
          </button>
          <button
            type="button"
            data-testid="producer-tab-telemetry"
            onClick={() => setActiveTab("telemetry")}
            className={
              activeTab === "telemetry"
                ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
            }
          >
            Ward Telemetry & T+1 Settlements
          </button>
        </nav>
      </header>

      <main className="mx-auto max-w-7xl space-y-4 px-4 py-4">
        {/* Top KPI Strip */}
        <section className="grid grid-cols-2 gap-3 lg:grid-cols-4">
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">7d Ward Sell-Through</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#0F172A]">
              {total7dVolume.toLocaleString()} Units
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">T+1 Settled Payouts</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#047857]">
              {formatKesCents(rec.settledCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">Closed-Loop Credit B2B</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#1E3A8A]">
              {formatKesCents(rec.closedLoopCreditFundedCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">ACA Counterfeit Flags</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#047857]">
              0 Alerts
            </p>
          </div>
        </section>

        {activeTab === "catalog" ? (
          <CatalogSupplyView
            state={state}
            actionError={actionError}
            onUpdatePricing={(params) => {
              try {
                setState(updateProducerSkuPricing(state, params));
                setActionError(null);
              } catch (err) {
                setActionError(
                  err instanceof ProducerCakViolationError || err instanceof Error
                    ? err.message
                    : "Pricing update rejected"
                );
              }
            }}
            onSwitchTrack={(params) => {
              try {
                setState(switchSkuSupplyTrack(state, params));
                setActionError(null);
              } catch (err) {
                setActionError(err instanceof Error ? err.message : "Track switch failed");
              }
            }}
            onRouteOrder={(orderId) => {
              try {
                setState(routeDualTrackB2bOrder(state, orderId));
                setActionError(null);
              } catch (err) {
                setActionError(err instanceof Error ? err.message : "Routing failed");
              }
            }}
          />
        ) : (
          <TelemetrySettlementView state={state} />
        )}
      </main>
    </div>
  );
}
