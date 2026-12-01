"use client";

import React, { useMemo, useState } from "react";
import { formatKesCents, parseKesInputToCents, computeKraTurnoverTaxCents } from "@shopy/ui-kit";
import type { Dictionary, Locale } from "@/lib/i18n";
import type { DeniAccount, InventorySkuItem } from "@/lib/seedData";
import type { CartLineInput, DukaTerminalState, PaymentMethod } from "@/lib/offlineLedger";

interface PosCounterViewProps {
  t: Dictionary;
  locale: Locale;
  state: DukaTerminalState;
  basket: CartLineInput[];
  onAddToBasket: (skuId: string) => void;
  onAdjustQty: (skuId: string, delta: number) => void;
  onClearBasket: () => void;
  onBreakBulkPack: (childSkuId: string) => Promise<void>;
  onUpdatePrice: (skuId: string, priceCents: number) => Promise<void>;
  onCheckout: (method: PaymentMethod, deniAccountId?: string) => Promise<void>;
}

export function PosCounterView({
  t,
  locale,
  state,
  basket,
  onAddToBasket,
  onAdjustQty,
  onClearBasket,
  onBreakBulkPack,
  onUpdatePrice,
  onCheckout,
}: PosCounterViewProps) {
  const [searchQuery, setSearchQuery] = useState("");
  const [editingSkuId, setEditingSkuId] = useState<string | null>(null);
  const [priceDraft, setPriceDraft] = useState("");
  const [selectedDeniId, setSelectedDeniId] = useState<string>(
    state.deniAccounts[0]?.id ?? ""
  );
  const [actionError, setActionError] = useState<string | null>(null);

  const quickKadogoSkus = useMemo(
    () =>
      state.inventory
        .filter((s) => s.quickKadogoCents !== null)
        .sort((a, b) => (a.quickKadogoCents ?? 0) - (b.quickKadogoCents ?? 0)),
    [state.inventory]
  );

  const filteredSkus = useMemo(() => {
    const q = searchQuery.trim().toLowerCase();
    if (!q) {
      return state.inventory;
    }
    return state.inventory.filter(
      (s) =>
        s.name.toLowerCase().includes(q) ||
        s.nameSw.toLowerCase().includes(q) ||
        s.gtin.toLowerCase().includes(q) ||
        s.skuId.toLowerCase().includes(q)
    );
  }, [searchQuery, state.inventory]);

  const basketLines = useMemo(() => {
    return basket
      .map((line) => {
        const sku = state.inventory.find((s) => s.skuId === line.skuId);
        if (!sku) return null;
        return {
          ...line,
          sku,
          lineTotalCents: sku.retailPriceCents * line.quantity,
        };
      })
      .filter((x): x is NonNullable<typeof x> => x !== null);
  }, [basket, state.inventory]);

  const basketTotalCents = basketLines.reduce((acc, l) => acc + l.lineTotalCents, 0);
  const basketKraTotCents = computeKraTurnoverTaxCents(basketTotalCents);

  const handleBarcodeSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    const q = searchQuery.trim().toLowerCase();
    if (!q) return;
    const exactMatch = state.inventory.find(
      (s) => s.gtin.toLowerCase() === q || s.skuId.toLowerCase() === q
    );
    const target = exactMatch ?? filteredSkus[0];
    if (target) {
      onAddToBasket(target.skuId);
      setSearchQuery("");
      setActionError(null);
    }
  };

  const handleSavePrice = async (sku: InventorySkuItem) => {
    try {
      const cents = parseKesInputToCents(priceDraft);
      if (cents <= 0) {
        setActionError("Price must exceed KES 0.00");
        return;
      }
      await onUpdatePrice(sku.skuId, cents);
      setEditingSkuId(null);
      setActionError(null);
    } catch (err) {
      setActionError(err instanceof Error ? err.message : "Invalid KES price input");
    }
  };

  const runCheckout = async (method: PaymentMethod) => {
    setActionError(null);
    try {
      await onCheckout(method, method === "DIGITAL_DENI" ? selectedDeniId : undefined);
    } catch (err) {
      setActionError(err instanceof Error ? err.message : "Checkout failed");
    }
  };

  const handleBreakPack = async (childSkuId: string) => {
    setActionError(null);
    try {
      await onBreakBulkPack(childSkuId);
    } catch (err) {
      setActionError(err instanceof Error ? err.message : "Deconsolidation failed");
    }
  };

  return (
    <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
      {/* Left 7 columns: Quick Kadogo Keys & SKU Grid */}
      <div className="space-y-4 lg:col-span-7">
        {/* Fast One-Handed Kadogo Keys (48px+ oversized targets) */}
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
          <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
            <div>
              <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
                {t.quickKadogoTitle}
              </h2>
              <p className="text-xs text-[#475569]">{t.quickKadogoHint}</p>
            </div>
          </div>

          <div className="grid grid-cols-1 gap-2 sm:grid-cols-3">
            {quickKadogoSkus.map((sku) => (
              <button
                key={sku.skuId}
                type="button"
                data-testid={`kadogo-quick-${sku.quickKadogoCents}`}
                onClick={() => onAddToBasket(sku.skuId)}
                className="flex min-h-[60px] flex-col items-start justify-between rounded border border-[#1E3A8A] bg-[#F8FAFC] px-3 py-2 text-left transition-colors hover:bg-[#1E3A8A] hover:text-[#FFFFFF]"
              >
                <span className="shopy-tabular text-base font-bold tabular-nums">
                  {formatKesCents(sku.retailPriceCents)}
                </span>
                <span className="text-xs font-medium opacity-90">
                  {locale === "sw" ? sku.nameSw : sku.name}
                </span>
              </button>
            ))}
          </div>
        </section>

        {/* Barcode Search & Inventory Table */}
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
          <form onSubmit={handleBarcodeSubmit} className="mb-3 flex gap-2">
            <input
              type="text"
              value={searchQuery}
              onChange={(e) => setSearchQuery(e.target.value)}
              placeholder={t.searchPlaceholder}
              aria-label={t.searchPlaceholder}
              className="min-h-[48px] flex-1 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-sm text-[#0F172A] placeholder:text-[#475569] focus:border-[#1E3A8A] focus:outline-none"
            />
          </form>

          {actionError && (
            <div
              role="alert"
              className="mb-3 rounded border border-[#B91C1C] bg-[#FEF2F2] px-3 py-2 text-xs font-medium text-[#B91C1C]"
            >
              {actionError}
            </div>
          )}

          <div className="divide-y divide-[#CBD5E1]">
            {filteredSkus.map((sku) => {
              const netAvail = sku.availableBaseUnits - sku.reservedB2cUnits;
              const isLow = netAvail > 0 && netAvail <= sku.lowStockThresholdUnits;
              const isOut = netAvail <= 0;
              const isEditing = editingSkuId === sku.skuId;

              return (
                <div
                  key={sku.skuId}
                  className="flex flex-col gap-3 py-3 sm:flex-row sm:items-center sm:justify-between"
                >
                  <div className="min-w-0 flex-1 space-y-1">
                    <div className="flex flex-wrap items-center gap-2">
                      <span className="text-sm font-semibold text-[#0F172A]">
                        {locale === "sw" ? sku.nameSw : sku.name}
                      </span>
                      <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-1.5 py-0.5 font-mono text-[11px] text-[#475569]">
                        {sku.gtin}
                      </span>
                      {isOut ? (
                        <span className="rounded bg-[#FEF2F2] px-2 py-0.5 text-xs font-semibold text-[#B91C1C]">
                          {t.outOfStock}
                        </span>
                      ) : isLow ? (
                        <span className="rounded bg-[#FFFBEB] px-2 py-0.5 text-xs font-semibold text-[#92400E]">
                          {t.lowStock} ({netAvail})
                        </span>
                      ) : (
                        <span className="rounded bg-[#ECFDF5] px-2 py-0.5 text-xs font-semibold text-[#047857]">
                          {t.inStock} ({netAvail})
                        </span>
                      )}
                    </div>

                    <div className="flex flex-wrap items-center gap-3 text-xs text-[#475569]">
                      <span>
                        {t.unitPrice}:{" "}
                        <strong className="shopy-tabular tabular-nums text-[#0F172A]">
                          {formatKesCents(sku.retailPriceCents)}
                        </strong>
                      </span>
                      <span title={t.nonBindingRrp}>
                        {t.nonBindingRrp}:{" "}
                        <span className="shopy-tabular tabular-nums">
                          {formatKesCents(sku.nonBindingRrpCents)}
                        </span>
                      </span>
                    </div>

                    {isEditing && (
                      <div className="mt-2 flex items-center gap-2">
                        <input
                          type="text"
                          value={priceDraft}
                          onChange={(e) => setPriceDraft(e.target.value)}
                          placeholder="e.g. 170.00"
                          aria-label={`New price for ${sku.name}`}
                          className="min-h-[40px] w-32 rounded border border-[#1E3A8A] bg-[#FFFFFF] px-2 text-sm tabular-nums"
                        />
                        <button
                          type="button"
                          onClick={() => handleSavePrice(sku)}
                          className="min-h-[40px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
                        >
                          {t.savePrice}
                        </button>
                      </div>
                    )}
                  </div>

                  <div className="flex flex-wrap items-center gap-2">
                    <button
                      type="button"
                      onClick={() => {
                        setEditingSkuId(isEditing ? null : sku.skuId);
                        setPriceDraft(formatKesCents(sku.retailPriceCents, false));
                      }}
                      className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#FFFFFF] px-3 text-xs font-semibold text-[#0F172A] hover:bg-[#F8FAFC]"
                    >
                      {t.editPrice}
                    </button>
                    {sku.parentSkuId && (
                      <button
                        type="button"
                        data-testid={`deconsolidate-${sku.skuId}`}
                        onClick={() => handleBreakPack(sku.skuId)}
                        className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-xs font-semibold text-[#0F172A] hover:bg-[#F1F5F9]"
                      >
                        {t.breakBulkPack} (+{sku.conversionFactor})
                      </button>
                    )}
                    <button
                      type="button"
                      data-testid={`add-sku-${sku.skuId}`}
                      onClick={() => onAddToBasket(sku.skuId)}
                      className="min-h-[48px] min-w-[76px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
                    >
                      +1
                    </button>
                  </div>
                </div>
              );
            })}
          </div>
        </section>
      </div>

      {/* Right 5 columns: Sticky Counter Checkout & Offline Merkle Audit Feed */}
      <div className="space-y-4 lg:col-span-5">
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
          <div className="mb-3 flex items-center justify-between border-b border-[#CBD5E1] pb-2">
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              {t.cartTitle}
            </h2>
            {basketLines.length > 0 && (
              <button
                type="button"
                onClick={onClearBasket}
                className="text-xs font-semibold text-[#B91C1C] hover:underline"
              >
                {t.clearCart}
              </button>
            )}
          </div>

          {basketLines.length === 0 ? (
            <p className="py-6 text-center text-sm text-[#475569]">{t.cartEmpty}</p>
          ) : (
            <div className="space-y-2">
              {basketLines.map((line) => (
                <div
                  key={line.skuId}
                  className="flex items-center justify-between gap-2 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 py-2"
                >
                  <div className="min-w-0 flex-1">
                    <p className="truncate text-sm font-medium text-[#0F172A]">
                      {locale === "sw" ? line.sku.nameSw : line.sku.name}
                    </p>
                    <p className="shopy-tabular text-xs tabular-nums text-[#475569]">
                      {line.quantity} x {formatKesCents(line.sku.retailPriceCents)}
                    </p>
                  </div>
                  <div className="flex items-center gap-1.5">
                    <button
                      type="button"
                      onClick={() => onAdjustQty(line.skuId, -1)}
                      className="min-h-[48px] min-w-[48px] rounded border border-[#CBD5E1] bg-[#FFFFFF] text-base font-bold text-[#0F172A]"
                      aria-label={`Decrease ${line.sku.name}`}
                    >
                      -
                    </button>
                    <span className="shopy-tabular w-7 text-center text-sm font-semibold tabular-nums">
                      {line.quantity}
                    </span>
                    <button
                      type="button"
                      onClick={() => onAdjustQty(line.skuId, 1)}
                      className="min-h-[48px] min-w-[48px] rounded border border-[#CBD5E1] bg-[#FFFFFF] text-base font-bold text-[#0F172A]"
                      aria-label={`Increase ${line.sku.name}`}
                    >
                      +
                    </button>
                  </div>
                  <div className="shopy-tabular min-w-[88px] text-right text-sm font-bold tabular-nums text-[#0F172A]">
                    {formatKesCents(line.lineTotalCents)}
                  </div>
                </div>
              ))}
            </div>
          )}

          <div className="mt-4 space-y-2 border-t border-[#CBD5E1] pt-3">
            <div className="flex items-baseline justify-between">
              <span className="text-sm font-medium text-[#475569]">{t.totalPayable}</span>
              <span
                data-testid="basket-total-kes"
                className="shopy-tabular text-2xl font-bold tabular-nums text-[#0F172A]"
              >
                {formatKesCents(basketTotalCents)}
              </span>
            </div>
            <div className="flex items-center justify-between text-xs text-[#475569]">
              <span>{t.kraShareNote}</span>
              <span className="shopy-tabular tabular-nums font-medium text-[#0F172A]">
                {formatKesCents(basketKraTotCents)}
              </span>
            </div>

            {state.deniAccounts.length > 0 && (
              <div className="pt-1">
                <label className="mb-1 block text-xs font-medium text-[#475569]">
                  {t.selectDeniCustomer}
                </label>
                <select
                  value={selectedDeniId}
                  onChange={(e) => setSelectedDeniId(e.target.value)}
                  className="min-h-[44px] w-full rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2 text-sm text-[#0F172A]"
                >
                  {state.deniAccounts.map((acc: DeniAccount) => (
                    <option key={acc.id} value={acc.id}>
                      {acc.customerName} ({acc.msisdn})
                    </option>
                  ))}
                </select>
              </div>
            )}

            <div className="grid grid-cols-1 gap-2 pt-2 sm:grid-cols-3">
              <button
                type="button"
                disabled={basketLines.length === 0}
                onClick={() => runCheckout("CASH")}
                className="min-h-[52px] rounded bg-[#1E3A8A] px-3 text-sm font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8] disabled:opacity-45"
              >
                {t.checkoutCash}
              </button>
              <button
                type="button"
                disabled={basketLines.length === 0}
                onClick={() => runCheckout("MPESA_BUY_GOODS")}
                className="min-h-[52px] rounded bg-[#047857] px-3 text-sm font-semibold text-[#FFFFFF] hover:opacity-95 disabled:opacity-45"
              >
                {t.checkoutMpesa}
              </button>
              <button
                type="button"
                disabled={basketLines.length === 0 || !selectedDeniId}
                onClick={() => runCheckout("DIGITAL_DENI")}
                className="min-h-[52px] rounded bg-[#B45309] px-3 text-sm font-semibold text-[#FFFFFF] hover:opacity-95 disabled:opacity-45"
              >
                {t.checkoutDeni}
              </button>
            </div>
          </div>
        </section>

        {/* Offline SHA-256 Merkle Chain Audit Panel */}
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
          <div className="mb-2 flex items-center justify-between">
            <h3 className="text-xs font-semibold uppercase tracking-wide text-[#0F172A]">
              {t.merkleChainTitle}
            </h3>
            <span className="rounded bg-[#ECFDF5] px-2 py-0.5 text-[11px] font-semibold text-[#047857]">
              {t.merkleChainValid}
            </span>
          </div>
          <p className="mb-3 truncate font-mono text-[11px] text-[#475569]">
            {t.merkleHeadLabel}: {state.merkleHeadHex}
          </p>
          <div className="max-h-56 space-y-1.5 overflow-y-auto">
            {state.outbox
              .slice()
              .reverse()
              .slice(0, 6)
              .map((ev) => (
                <div
                  key={ev.idempotencyKey}
                  className="flex items-center justify-between gap-2 rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 py-1.5 text-xs"
                >
                  <div className="min-w-0 flex-1">
                    <div className="flex items-center gap-1.5 font-medium text-[#0F172A]">
                      <span className="shopy-tabular font-mono text-[11px] tabular-nums">
                        #{ev.seqNo}
                      </span>
                      <span className="truncate">{ev.payloadSummary}</span>
                    </div>
                    <p className="truncate font-mono text-[10px] text-[#475569]">
                      leaf={ev.leafHashHex.slice(0, 16)}...
                    </p>
                  </div>
                  <span
                    className={
                      ev.syncStatus === "SYNCED_MERKLE_CONFIRMED"
                        ? "rounded bg-[#ECFDF5] px-1.5 py-0.5 text-[10px] font-semibold text-[#047857]"
                        : "rounded bg-[#FFFBEB] px-1.5 py-0.5 text-[10px] font-semibold text-[#92400E]"
                    }
                  >
                    {ev.syncStatus === "SYNCED_MERKLE_CONFIRMED" ? "SYNCED" : "QUEUED"}
                  </span>
                </div>
              ))}
          </div>
        </section>
      </div>
    </div>
  );
}
