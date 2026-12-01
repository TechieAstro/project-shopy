"use client";

import React from "react";
import { formatKesCents } from "@shopy/ui-kit";
import { reconcileB2bSettlementTotals } from "@/lib/producerStore";
import type { ProducerConsoleState } from "@/lib/types";

interface TelemetrySettlementViewProps {
  state: ProducerConsoleState;
}

export function TelemetrySettlementView({ state }: TelemetrySettlementViewProps) {
  const rec = reconcileB2bSettlementTotals(state);

  return (
    <div className="space-y-5">
      {/* Aggregated Anonymized Ward-Level Sell-Through & 48-72h Stockout Heat Alerts */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Anonymized Ward-Level Sell-Through & 48–72h Stockout Heat Alerts
            </h2>
            <p className="text-xs text-[#475569]">
              Powered by Phase 6 Croston/SBA & LightGBM forecaster • Zero per-duka retail price
              exposure (CAK Sec 21(4))
            </p>
          </div>
        </div>

        <div className="overflow-x-auto">
          <table className="w-full border-collapse text-left text-xs">
            <thead>
              <tr className="border-b border-[#CBD5E1] bg-[#F8FAFC] text-[#475569]">
                <th className="px-3 py-2 font-semibold">Ward / SKU</th>
                <th className="px-3 py-2 font-semibold">Regime</th>
                <th className="px-3 py-2 text-right font-semibold">7d Units Sold</th>
                <th className="px-3 py-2 text-right font-semibold">Active Dukas</th>
                <th className="px-3 py-2 text-right font-semibold">48h Stockout Heat</th>
                <th className="px-3 py-2 text-right font-semibold">72h Stockout Heat</th>
                <th className="px-3 py-2 text-right font-semibold">Ward Safety Stock</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-[#CBD5E1]">
              {state.wardTelemetry.map((row) => (
                <tr key={row.skuId} className="hover:bg-[#F8FAFC]">
                  <td className="px-3 py-2.5">
                    <span className="font-semibold text-[#0F172A]">{row.skuName}</span>
                    <p className="text-[11px] text-[#475569]">{row.wardName}</p>
                  </td>
                  <td className="px-3 py-2.5 font-mono text-[11px] font-semibold text-[#0F172A]">
                    {row.demandRegime}
                  </td>
                  <td className="shopy-tabular px-3 py-2.5 text-right font-bold tabular-nums text-[#0F172A]">
                    {row.aggregatedUnitsSold7d.toLocaleString()}
                  </td>
                  <td className="shopy-tabular px-3 py-2.5 text-right tabular-nums text-[#0F172A]">
                    {row.activeStockingDukas}
                  </td>
                  <td className="px-3 py-2.5 text-right">
                    <span
                      className={
                        row.stockoutRisk48hPct >= 50
                          ? "shopy-tabular rounded bg-[#FEF2F2] px-2 py-0.5 font-bold tabular-nums text-[#B91C1C]"
                          : row.stockoutRisk48hPct >= 30
                          ? "shopy-tabular rounded bg-[#FFFBEB] px-2 py-0.5 font-bold tabular-nums text-[#92400E]"
                          : "shopy-tabular rounded bg-[#ECFDF5] px-2 py-0.5 font-semibold tabular-nums text-[#047857]"
                      }
                    >
                      {row.stockoutRisk48hPct}%
                    </span>
                  </td>
                  <td className="shopy-tabular px-3 py-2.5 text-right font-semibold tabular-nums text-[#0F172A]">
                    {row.stockoutRisk72hPct}%
                  </td>
                  <td className="shopy-tabular px-3 py-2.5 text-right tabular-nums text-[#0F172A]">
                    {row.recommendedWardSafetyUnits.toLocaleString()} units
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </section>

      {/* FIFO Batch Expiry & 2D Provenance Verification Logs */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <h2 className="mb-3 border-b border-[#CBD5E1] pb-2 text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
          Factory-to-Shelf 2D Barcode Provenance & FIFO Expiry Logs
        </h2>
        <div className="divide-y divide-[#CBD5E1]">
          {state.provenanceLogs.map((log) => (
            <div
              key={log.batchCode}
              className="flex flex-wrap items-center justify-between gap-2 py-2.5 text-xs"
            >
              <div>
                <span className="font-mono font-bold text-[#0F172A]">{log.batchCode}</span> •{" "}
                <span className="font-semibold text-[#0F172A]">{log.skuName}</span>
                <p className="text-[#475569]">
                  Mfg: {log.manufacturedDate} • FIFO Expiry: {log.expiryDate} •{" "}
                  {log.packsInBatch} packs
                </p>
              </div>
              <div className="flex items-center gap-2">
                <span className="rounded bg-[#ECFDF5] px-2 py-0.5 font-semibold text-[#047857]">
                  ACA Counterfeits: {log.acaCounterfeitAlerts}
                </span>
                <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2 py-0.5 font-mono font-semibold text-[#0F172A]">
                  {log.qrHandshakeStatus}
                </span>
              </div>
            </div>
          ))}
        </div>
      </section>

      {/* Closed-Loop T+1 M-PESA B2B Settlement Reconciliation Ledger */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Closed-Loop T+1 M-PESA B2B Settlement Reconciliation
            </h2>
            <p className="text-xs text-[#475569]">
              Direct B2B paybill {state.settlementPaybill} payouts funded by closed-loop duka
              inventory credit • Zero cash leak
            </p>
          </div>
          <span
            data-testid="settlement-reconcile-badge"
            className="rounded bg-[#ECFDF5] px-2.5 py-1 text-xs font-bold text-[#047857]"
          >
            {rec.exactBalanceValid
              ? "DOUBLE-ENTRY RECONCILED (GROSS - FEE = NET)"
              : "RECONCILIATION MISMATCH"}
          </span>
        </div>

        <div className="mb-3 grid grid-cols-1 gap-3 sm:grid-cols-3">
          <div className="rounded border border-[#CBD5E1] bg-[#ECFDF5] p-3">
            <p className="text-xs font-medium text-[#047857]">Settled T+1 Net Payout</p>
            <p
              data-testid="settled-net-total"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#047857]"
            >
              {formatKesCents(rec.settledCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3">
            <p className="text-xs font-medium text-[#475569]">Scheduled T+1 Payout</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#0F172A]">
              {formatKesCents(rec.scheduledT1Cents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3">
            <p className="text-xs font-medium text-[#475569]">Closed-Loop Credit Funded Volume</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#1E3A8A]">
              {formatKesCents(rec.closedLoopCreditFundedCents)}
            </p>
          </div>
        </div>

        <div className="divide-y divide-[#CBD5E1]">
          {state.settlements.map((s) => (
            <div
              key={s.settlementId}
              className="flex flex-wrap items-center justify-between gap-3 py-2.5 text-xs"
            >
              <div>
                <span className="font-mono font-bold text-[#0F172A]">{s.settlementId}</span> •{" "}
                <span className="font-semibold text-[#0F172A]">{s.distributorOrDepotName}</span>{" "}
                <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-1.5 py-0.5 font-mono text-[10px]">
                  {s.darajaTxRef}
                </span>
                <p className="text-[#475569]">
                  Order {s.b2bOrderId} • {s.fundingSource} • Paybill {s.paybillShortcode}
                </p>
              </div>
              <div className="text-right">
                <p className="shopy-tabular font-bold tabular-nums text-[#0F172A]">
                  Net {formatKesCents(s.netProducerPayoutCents)}
                </p>
                <p className="shopy-tabular text-[11px] tabular-nums text-[#475569]">
                  Gross {formatKesCents(s.grossInvoiceCents)} - Fee{" "}
                  {formatKesCents(s.platformFeeCents)} ({s.status})
                </p>
              </div>
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
