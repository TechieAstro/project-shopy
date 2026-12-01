"use client";

import React from "react";
import { formatKesCents } from "@shopy/ui-kit";
import type { Dictionary } from "@/lib/i18n";
import type { DraftRestockLine } from "@/lib/seedData";

interface RestockCartViewProps {
  t: Dictionary;
  lines: DraftRestockLine[];
  onApproveAll: () => Promise<void>;
}

export function RestockCartView({ t, lines, onApproveAll }: RestockCartViewProps) {
  const unapproved = lines.filter((l) => !l.approved);
  const totalPendingCents = unapproved.reduce(
    (acc, l) => acc + l.recommendedPacks * l.wholesalePackCents,
    0
  );

  return (
    <div className="space-y-4">
      <div className="rounded border border-[#1E3A8A] bg-[#F8FAFC] px-4 py-3 text-xs font-medium text-[#0F172A]">
        {t.cakIsolationNote}
      </div>

      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-3">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              {t.restockTitle}
            </h2>
            <p className="text-xs text-[#475569]">{t.restockSubtitle}</p>
          </div>
          <button
            type="button"
            disabled={unapproved.length === 0}
            onClick={onApproveAll}
            className="min-h-[48px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8] disabled:opacity-45"
          >
            {unapproved.length > 0
              ? `${t.approveRestockCart} (${formatKesCents(totalPendingCents)})`
              : t.restockApproved}
          </button>
        </div>

        <div className="divide-y divide-[#CBD5E1]">
          {lines.map((line) => (
            <div
              key={line.orderSkuId}
              className="flex flex-col justify-between gap-3 py-3 sm:flex-row sm:items-center"
            >
              <div className="space-y-1">
                <div className="flex flex-wrap items-center gap-2">
                  <span className="text-sm font-semibold text-[#0F172A]">{line.skuName}</span>
                  <span className="rounded bg-[#FFFBEB] px-2 py-0.5 text-xs font-semibold text-[#92400E]">
                    {t.stockoutRisk48h}: {line.stockoutProb48hPct}%
                  </span>
                  <span
                    className={
                      line.approved
                        ? "rounded bg-[#ECFDF5] px-2 py-0.5 text-xs font-semibold text-[#047857]"
                        : "rounded bg-[#F8FAFC] border border-[#CBD5E1] px-2 py-0.5 text-xs font-semibold text-[#0F172A]"
                    }
                  >
                    {line.approved ? "APPROVED" : "DRAFT"}
                  </span>
                </div>
                <p className="shopy-tabular text-xs tabular-nums text-[#475569]">
                  {t.safetyStock}: {line.safetyStockUnits} • {t.recommendedPacks}:{" "}
                  {line.recommendedPacks} • {t.nonBindingRrp}:{" "}
                  {formatKesCents(line.nonBindingRrpUnitCents)}
                </p>
              </div>

              <div className="shopy-tabular text-right text-base font-bold tabular-nums text-[#0F172A]">
                {formatKesCents(line.recommendedPacks * line.wholesalePackCents)}
              </div>
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
