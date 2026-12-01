"use client";

import React, { useState } from "react";
import {
  NON_BINDING_RRP_LABEL,
  deconsolidatePackCogsCents,
  formatKesCents,
  parseKesInputToCents,
} from "@shopy/ui-kit";
import type { ProducerConsoleState, ProducerSkuItem, SupplyTrack } from "@/lib/types";

interface CatalogSupplyViewProps {
  state: ProducerConsoleState;
  onUpdatePricing: (params: {
    skuId: string;
    newWholesalePackCents: number;
    newNonBindingRrpUnitCents: number;
  }) => void;
  onSwitchTrack: (params: {
    skuId: string;
    track: SupplyTrack;
    distributorPartnerId?: string | null;
    distributorTerritory?: string | null;
  }) => void;
  onRouteOrder: (orderId: string) => void;
  actionError: string | null;
}

export function CatalogSupplyView({
  state,
  onUpdatePricing,
  onSwitchTrack,
  onRouteOrder,
  actionError,
}: CatalogSupplyViewProps) {
  const [editingSkuId, setEditingSkuId] = useState<string | null>(null);
  const [wholesaleInput, setWholesaleInput] = useState("");
  const [rrpInput, setRrpInput] = useState("");
  const [inputErr, setInputErr] = useState<string | null>(null);

  const startEdit = (sku: ProducerSkuItem) => {
    setEditingSkuId(sku.skuId);
    setWholesaleInput(formatKesCents(sku.baseWholesalePackCents, false));
    setRrpInput(formatKesCents(sku.nonBindingRrpUnitCents, false));
    setInputErr(null);
  };

  const commitEdit = (sku: ProducerSkuItem) => {
    try {
      const wsCents = parseKesInputToCents(wholesaleInput);
      const rrpCents = parseKesInputToCents(rrpInput);
      onUpdatePricing({
        skuId: sku.skuId,
        newWholesalePackCents: wsCents,
        newNonBindingRrpUnitCents: rrpCents,
      });
      setEditingSkuId(null);
      setInputErr(null);
    } catch (err) {
      setInputErr(err instanceof Error ? err.message : "Invalid currency amount");
    }
  };

  return (
    <div className="space-y-5">
      {/* CAK Section 21(4) Mandatory Legal Guard Notice */}
      <div
        data-testid="cak-compliance-banner"
        className="rounded border border-[#1E3A8A] bg-[#FFFFFF] px-4 py-3 text-xs font-medium text-[#0F172A]"
      >
        <strong className="uppercase text-[#1E3A8A]">
          Competition Act (Cap. 504) Section 21(4) Compliance:
        </strong>{" "}
        Suggested unit retail figures are published strictly as{" "}
        <strong>{NON_BINDING_RRP_LABEL.en}</strong>. Duka retail price autonomy is architecturally
        protected; zero retail price locking or merchant punitive demotion exists, and per-duka
        live retail prices are hidden.
      </div>

      {(actionError || inputErr) && (
        <div
          role="alert"
          className="rounded border border-[#B91C1C] bg-[#FEF2F2] px-4 py-3 text-xs font-semibold text-[#B91C1C]"
        >
          {actionError ?? inputErr}
        </div>
      )}

      {/* SKU Catalog & Bulk-to-Kadogo Factory-Gate Tiers */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Master SKU Catalog, Bulk-to-Kadogo Hierarchy & Factory-Gate Pricing
            </h2>
            <p className="text-xs text-[#475569]">
              Track A (Direct Factory-Gate) & Track B (Authorized Regional Distributor API)
            </p>
          </div>
        </div>

        <div className="space-y-3">
          {state.skus.map((sku) => {
            const decons = deconsolidatePackCogsCents(
              sku.baseWholesalePackCents,
              sku.conversionFactor
            );
            const isEditing = editingSkuId === sku.skuId;

            return (
              <div
                key={sku.skuId}
                data-testid={`producer-sku-${sku.skuId}`}
                className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3"
              >
                <div className="flex flex-wrap items-start justify-between gap-3">
                  <div className="space-y-1">
                    <div className="flex flex-wrap items-center gap-2">
                      <span className="text-sm font-bold text-[#0F172A]">{sku.name}</span>
                      <span className="rounded border border-[#CBD5E1] bg-[#FFFFFF] px-1.5 py-0.5 font-mono text-[11px] text-[#475569]">
                        GTIN {sku.gtin}
                      </span>
                      <span className="rounded bg-[#ECFDF5] px-2 py-0.5 text-[11px] font-semibold text-[#047857]">
                        {sku.kebsPermitCode}
                      </span>
                    </div>
                    <p className="text-xs text-[#475569]">
                      Deconsolidation: 1 Bulk Pack &rarr; {sku.conversionFactor}x{" "}
                      {sku.kadogoChildLabel} (Implied Base Wholesale:{" "}
                      <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                        {formatKesCents(decons.unitCogsCents)}
                      </span>
                      )
                    </p>
                  </div>

                  <div className="flex flex-wrap items-center gap-2">
                    <span
                      data-testid={`sku-track-badge-${sku.skuId}`}
                      className={
                        sku.supplyTrack === "DIRECT_FACTORY_GATE"
                          ? "rounded bg-[#1E3A8A] px-2.5 py-1 text-xs font-semibold text-[#FFFFFF]"
                          : "rounded bg-[#0F172A] px-2.5 py-1 text-xs font-semibold text-[#FFFFFF]"
                      }
                    >
                      {sku.supplyTrack === "DIRECT_FACTORY_GATE"
                        ? "Track A: Direct Factory-Gate"
                        : `Track B: Distributor (${sku.distributorTerritory})`}
                    </span>

                    <button
                      type="button"
                      data-testid={`switch-track-${sku.skuId}`}
                      onClick={() =>
                        onSwitchTrack({
                          skuId: sku.skuId,
                          track:
                            sku.supplyTrack === "DIRECT_FACTORY_GATE"
                              ? "AUTHORIZED_DISTRIBUTOR_API"
                              : "DIRECT_FACTORY_GATE",
                          distributorPartnerId: "dist-kasarani-fmcg-01",
                          distributorTerritory: "Zimmerman / Roysambu Territory",
                        })
                      }
                      className="min-h-[38px] rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2.5 text-xs font-semibold text-[#0F172A] hover:bg-[#F1F5F9]"
                    >
                      Switch Track
                    </button>
                  </div>
                </div>

                {/* Wholesale Tiers + Non-Binding RRP */}
                <div className="mt-3 grid grid-cols-1 gap-2 border-t border-[#CBD5E1] pt-3 sm:grid-cols-3">
                  <div>
                    <p className="text-[11px] font-medium text-[#475569]">
                      Factory-Gate Wholesale (1+ Packs)
                    </p>
                    <p className="shopy-tabular text-sm font-bold tabular-nums text-[#0F172A]">
                      {formatKesCents(sku.baseWholesalePackCents)}
                    </p>
                  </div>
                  <div>
                    <p className="text-[11px] font-medium text-[#475569]">Volume Break Tiers</p>
                    <p className="shopy-tabular text-xs tabular-nums text-[#0F172A]">
                      {sku.wholesaleTiers
                        .map((t) => `${t.minPacks}+ @ ${formatKesCents(t.packWholesaleCents)}`)
                        .join(" • ")}
                    </p>
                  </div>
                  <div className="flex items-center justify-between gap-2">
                    <div>
                      <p className="text-[11px] font-semibold text-[#1E3A8A]">
                        {NON_BINDING_RRP_LABEL.en}
                      </p>
                      <p
                        data-testid={`rrp-value-${sku.skuId}`}
                        className="shopy-tabular text-sm font-bold tabular-nums text-[#0F172A]"
                      >
                        {formatKesCents(sku.nonBindingRrpUnitCents)}
                      </p>
                    </div>
                    <button
                      type="button"
                      data-testid={`edit-pricing-${sku.skuId}`}
                      onClick={() => (isEditing ? setEditingSkuId(null) : startEdit(sku))}
                      className="min-h-[38px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
                    >
                      Update Tiers / RRP
                    </button>
                  </div>
                </div>

                {isEditing && (
                  <div className="mt-3 flex flex-wrap items-center gap-2 rounded border border-[#1E3A8A] bg-[#FFFFFF] p-3">
                    <label className="text-xs font-medium text-[#475569]">
                      Pack Wholesale (KES):
                      <input
                        type="text"
                        aria-label={`Wholesale price for ${sku.skuId}`}
                        value={wholesaleInput}
                        onChange={(e) => setWholesaleInput(e.target.value)}
                        className="ml-1.5 min-h-[38px] w-28 rounded border border-[#CBD5E1] px-2 text-xs tabular-nums"
                      />
                    </label>
                    <label className="text-xs font-medium text-[#475569]">
                      Non-Binding RRP Unit (KES):
                      <input
                        type="text"
                        aria-label={`Non-binding RRP for ${sku.skuId}`}
                        value={rrpInput}
                        onChange={(e) => setRrpInput(e.target.value)}
                        className="ml-1.5 min-h-[38px] w-28 rounded border border-[#CBD5E1] px-2 text-xs tabular-nums"
                      />
                    </label>
                    <button
                      type="button"
                      data-testid={`save-pricing-${sku.skuId}`}
                      onClick={() => commitEdit(sku)}
                      className="min-h-[38px] rounded bg-[#047857] px-3 text-xs font-semibold text-[#FFFFFF]"
                    >
                      Save Catalog Terms
                    </button>
                  </div>
                )}
              </div>
            );
          })}
        </div>
      </section>

      {/* Dual-Track B2B Order Fulfillment Routing */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <h2 className="mb-3 border-b border-[#CBD5E1] pb-2 text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
          Active B2B Restock Dispatch Queue (Track A Factory vs Track B Distributor API)
        </h2>
        <div className="divide-y divide-[#CBD5E1]">
          {state.pendingOrders.map((ord) => (
            <div
              key={ord.orderId}
              data-testid={`b2b-order-${ord.orderId}`}
              className="flex flex-wrap items-center justify-between gap-3 py-3"
            >
              <div>
                <div className="flex flex-wrap items-center gap-2">
                  <span className="font-mono text-sm font-bold text-[#0F172A]">{ord.orderId}</span>
                  <span className="text-sm font-semibold text-[#0F172A]">
                    {ord.skuName} ({ord.packs} packs)
                  </span>
                  <span className="shopy-tabular font-mono text-xs font-bold tabular-nums text-[#1E3A8A]">
                    {formatKesCents(ord.wholesaleCents)}
                  </span>
                </div>
                <p className="text-xs text-[#475569]">
                  Node: {ord.targetFulfillmentNode} • Status:{" "}
                  <strong data-testid={`b2b-order-status-${ord.orderId}`}>{ord.status}</strong>
                </p>
              </div>
              <button
                type="button"
                data-testid={`route-order-${ord.orderId}`}
                disabled={ord.status !== "QUEUED_DISPATCH"}
                onClick={() => onRouteOrder(ord.orderId)}
                className="min-h-[40px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8] disabled:opacity-45"
              >
                Dispatch via Active Track
              </button>
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
