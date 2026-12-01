"use client";

import React, { useCallback, useEffect, useRef, useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import { DICTIONARY, type Locale } from "@/lib/i18n";
import {
  type CartLineInput,
  type DukaTerminalState,
  OfflineDukaLedger,
  type PaymentMethod,
  createInitialTerminalState,
} from "@/lib/offlineLedger";
import { INITIAL_DUKA_PROFILE } from "@/lib/seedData";
import { DeniLedgerView } from "./DeniLedgerView";
import { KraVaultView } from "./KraVaultView";
import { PosCounterView } from "./PosCounterView";
import { RestockCartView } from "./RestockCartView";

type ActiveTab = "pos" | "deni" | "kra" | "restock";

interface DukaPosTerminalProps {
  ledgerInstance?: OfflineDukaLedger;
  initialLocale?: Locale;
}

export function DukaPosTerminal({
  ledgerInstance,
  initialLocale = "en",
}: DukaPosTerminalProps) {
  const ledgerRef = useRef<OfflineDukaLedger | null>(ledgerInstance ?? null);
  if (!ledgerRef.current) {
    ledgerRef.current = new OfflineDukaLedger();
  }

  const [locale, setLocale] = useState<Locale>(initialLocale);
  const [activeTab, setActiveTab] = useState<ActiveTab>("pos");
  const [isOffline, setIsOffline] = useState<boolean>(false);
  const [isSyncing, setIsSyncing] = useState<boolean>(false);
  const [state, setState] = useState<DukaTerminalState>(() =>
    ledgerRef.current ? ledgerRef.current.getSnapshot() : createInitialTerminalState()
  );
  const [basket, setBasket] = useState<CartLineInput[]>([]);

  const t = DICTIONARY[locale];

  useEffect(() => {
    let active = true;
    ledgerRef.current?.hydrate().then((hydrated) => {
      if (active) {
        setState(hydrated);
      }
    });

    if (typeof navigator !== "undefined" && typeof navigator.onLine === "boolean") {
      setIsOffline(!navigator.onLine);
      const goOffline = () => setIsOffline(true);
      const goOnline = () => setIsOffline(false);
      window.addEventListener("offline", goOffline);
      window.addEventListener("online", goOnline);
      return () => {
        active = false;
        window.removeEventListener("offline", goOffline);
        window.removeEventListener("online", goOnline);
      };
    }
    return () => {
      active = false;
    };
  }, []);

  useEffect(() => {
    if (typeof window !== "undefined" && "serviceWorker" in navigator) {
      navigator.serviceWorker.register("/sw.js").catch(() => undefined);
    }
  }, []);

  const refreshState = useCallback(() => {
    if (ledgerRef.current) {
      setState(ledgerRef.current.getSnapshot());
    }
  }, []);

  const handleAddToBasket = (skuId: string) => {
    setBasket((prev) => {
      const existing = prev.find((l) => l.skuId === skuId);
      if (existing) {
        return prev.map((l) =>
          l.skuId === skuId ? { ...l, quantity: l.quantity + 1 } : l
        );
      }
      return [...prev, { skuId, quantity: 1 }];
    });
  };

  const handleAdjustQty = (skuId: string, delta: number) => {
    setBasket((prev) =>
      prev
        .map((l) => (l.skuId === skuId ? { ...l, quantity: l.quantity + delta } : l))
        .filter((l) => l.quantity > 0)
    );
  };

  const handleSync = async () => {
    if (isOffline || !ledgerRef.current) return;
    setIsSyncing(true);
    try {
      await ledgerRef.current.syncPendingOutbox();
      refreshState();
    } finally {
      setIsSyncing(false);
    }
  };

  const queuedCount = state.outbox.filter((e) => e.syncStatus === "QUEUED_OFFLINE").length;
  const totalDeniCents = state.deniAccounts.reduce((acc, a) => acc + a.balanceCents, 0);
  const pendingRestockCents = state.draftRestock
    .filter((l) => !l.approved)
    .reduce((acc, l) => acc + l.recommendedPacks * l.wholesalePackCents, 0);

  return (
    <div className="min-h-screen bg-[#F8FAFC] text-[#0F172A]">
      {/* Deep Slate Navy Enterprise Header Chrome */}
      <header className="border-b border-[#1E293B] bg-[#0F172A] text-[#FFFFFF]">
        <div className="mx-auto flex max-w-7xl flex-wrap items-center justify-between gap-3 px-4 py-3">
          <div>
            <div className="flex items-center gap-2.5">
              <h1 className="text-base font-bold tracking-tight">{t.appTitle}</h1>
              <span className="rounded bg-[#1E3A8A] px-2 py-0.5 text-[11px] font-semibold">
                {INITIAL_DUKA_PROFILE.dukaName}
              </span>
            </div>
            <p className="text-xs text-[#CBD5E1]">
              {t.shopSubline} • Till {INITIAL_DUKA_PROFILE.mpesaTill}
            </p>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            {/* Solid zero-blinking connectivity badge (clickable in pilot/ops mode to test offline) */}
            <button
              type="button"
              data-testid="network-mode-toggle"
              onClick={() => setIsOffline((v) => !v)}
              className={
                isOffline
                  ? "min-h-[40px] rounded bg-[#B45309] px-3 text-xs font-semibold text-[#FFFFFF]"
                  : "min-h-[40px] rounded bg-[#047857] px-3 text-xs font-semibold text-[#FFFFFF]"
              }
            >
              {isOffline ? t.statusOffline : t.statusOnline}
            </button>

            <button
              type="button"
              data-testid="sync-outbox-btn"
              disabled={isOffline || isSyncing || queuedCount === 0}
              onClick={handleSync}
              className="min-h-[40px] rounded border border-[#CBD5E1] bg-[#1E293B] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1E3A8A] disabled:opacity-50"
            >
              {isSyncing ? t.syncing : `${t.syncNow} (${queuedCount})`}
            </button>

            <button
              type="button"
              data-testid="locale-toggle-btn"
              onClick={() => setLocale((l) => (l === "en" ? "sw" : "en"))}
              className="min-h-[40px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
            >
              {t.langLabel}
            </button>
          </div>
        </div>

        {/* Navigation Tabs */}
        <nav className="mx-auto flex max-w-7xl gap-1 overflow-x-auto px-4 pb-2">
          {(
            [
              ["pos", t.navPos],
              ["deni", t.navDeni],
              ["kra", t.navKra],
              ["restock", t.navRestock],
            ] as const
          ).map(([tabId, label]) => (
            <button
              key={tabId}
              type="button"
              data-testid={`nav-tab-${tabId}`}
              onClick={() => setActiveTab(tabId)}
              className={
                activeTab === tabId
                  ? "min-h-[44px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF]"
                  : "min-h-[44px] rounded px-4 text-sm font-medium text-[#CBD5E1] hover:bg-[#1E293B] hover:text-[#FFFFFF]"
              }
            >
              {label}
            </button>
          ))}
        </nav>
      </header>

      {/* Main Institutional Workspace */}
      <main className="mx-auto max-w-7xl space-y-4 px-4 py-4">
        {/* Top KPI Ledger Strip */}
        <section className="grid grid-cols-2 gap-3 lg:grid-cols-5">
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kpiSalesToday}</p>
            <p
              data-testid="kpi-sales-today"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#0F172A]"
            >
              {formatKesCents(state.totalSalesTodayCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kpiKraReserve}</p>
            <p
              data-testid="kpi-kra-reserve"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#047857]"
            >
              {formatKesCents(state.kraTotAccruedCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kpiCustomerDeni}</p>
            <p
              data-testid="kpi-customer-deni"
              className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#B45309]"
            >
              {formatKesCents(totalDeniCents)}
            </p>
          </div>
          <div className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3">
            <p className="text-xs font-medium text-[#475569]">{t.kpiPendingRestock}</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#1E3A8A]">
              {formatKesCents(pendingRestockCents)}
            </p>
          </div>
          <div className="col-span-2 rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3 lg:col-span-1">
            <p className="text-xs font-medium text-[#475569]">{t.lastLatency}</p>
            <p className="shopy-tabular mt-1 text-lg font-bold tabular-nums text-[#0F172A]">
              {state.lastLocalWriteLatencyMs.toFixed(1)} ms
            </p>
          </div>
        </section>

        {activeTab === "pos" && (
          <PosCounterView
            t={t}
            locale={locale}
            state={state}
            basket={basket}
            onAddToBasket={handleAddToBasket}
            onAdjustQty={handleAdjustQty}
            onClearBasket={() => setBasket([])}
            onBreakBulkPack={async (childSkuId) => {
              await ledgerRef.current?.deconsolidateParentPack(childSkuId);
              refreshState();
            }}
            onUpdatePrice={async (skuId, cents) => {
              await ledgerRef.current?.updateMerchantRetailPrice(skuId, cents);
              refreshState();
            }}
            onCheckout={async (method, deniAccountId) => {
              await ledgerRef.current?.recordPosSale({
                lines: basket,
                paymentMethod: method,
                deniAccountId,
              });
              setBasket([]);
              refreshState();
            }}
          />
        )}

        {activeTab === "deni" && (
          <DeniLedgerView
            t={t}
            locale={locale}
            accounts={state.deniAccounts}
            onAddCustomer={async (params) => {
              await ledgerRef.current?.addManualDeniCustomer(params);
              refreshState();
            }}
            onSendSmsReminder={async (accountId) => {
              await ledgerRef.current?.queueDeniSmsReminder(accountId, locale);
              refreshState();
            }}
            onRecordRepayment={async (accountId, amountCents) => {
              await ledgerRef.current?.recordDeniRepayment(accountId, amountCents);
              refreshState();
            }}
          />
        )}

        {activeTab === "kra" && <KraVaultView t={t} state={state} />}

        {activeTab === "restock" && (
          <RestockCartView
            t={t}
            lines={state.draftRestock}
            onApproveAll={async () => {
              await ledgerRef.current?.approveDraftRestockCart();
              refreshState();
            }}
          />
        )}
      </main>
    </div>
  );
}
