"use client";

import React from "react";
import { formatKesCents } from "@shopy/ui-kit";
import type { Dictionary } from "@/lib/i18n";
import type { DukaTerminalState } from "@/lib/offlineLedger";
import { INITIAL_DUKA_PROFILE } from "@/lib/seedData";

interface KraVaultViewProps {
  t: Dictionary;
  state: DukaTerminalState;
}

export function KraVaultView({ t, state }: KraVaultViewProps) {
  const salesEvents = state.outbox.filter((e) => e.kind === "POS_SALE");
  const syncedCount = salesEvents.filter((e) => e.syncStatus === "SYNCED_MERKLE_CONFIRMED").length;
  const queuedCount = salesEvents.length - syncedCount;

  return (
    <div className="space-y-4">
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              {t.kraVaultTitle}
            </h2>
            <p className="text-xs text-[#475569]">{t.kraRateNotice}</p>
          </div>
          <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 py-1 font-mono text-xs text-[#0F172A]">
            {INITIAL_DUKA_PROFILE.etimsSerial}
          </span>
        </div>

        <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
          <div className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kraGrossSales}</p>
            <p className="shopy-tabular mt-1 text-xl font-bold tabular-nums text-[#0F172A]">
              {formatKesCents(state.totalSalesTodayCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#ECFDF5] p-3">
            <p className="text-xs font-medium text-[#047857]">{t.kraTaxAccrued}</p>
            <p className="shopy-tabular mt-1 text-xl font-bold tabular-nums text-[#047857]">
              {formatKesCents(state.kraTotAccruedCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kraEtimsSynced}</p>
            <p className="shopy-tabular mt-1 text-xl font-bold tabular-nums text-[#0F172A]">
              {syncedCount} SYNCED / {queuedCount} QUEUED
            </p>
          </div>
        </div>
      </section>
    </div>
  );
}
