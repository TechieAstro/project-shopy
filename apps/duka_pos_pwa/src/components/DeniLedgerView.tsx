"use client";

import React, { useState } from "react";
import { formatKesCents } from "@shopy/ui-kit";
import type { Dictionary, Locale } from "@/lib/i18n";
import type { DeniAccount } from "@/lib/seedData";

interface DeniLedgerViewProps {
  t: Dictionary;
  locale: Locale;
  accounts: DeniAccount[];
  onAddCustomer: (params: { customerName: string; msisdn: string; dueDate: string }) => Promise<void>;
  onSendSmsReminder: (accountId: string) => Promise<void>;
  onRecordRepayment: (accountId: string, amountCents: number) => Promise<void>;
}

export function DeniLedgerView({
  t,
  accounts,
  onAddCustomer,
  onSendSmsReminder,
  onRecordRepayment,
}: DeniLedgerViewProps) {
  const [name, setName] = useState("");
  const [phone, setPhone] = useState("+2547");
  const [dueDate, setDueDate] = useState("2026-12-15");
  const [statusNotice, setStatusNotice] = useState<string | null>(null);

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    try {
      await onAddCustomer({ customerName: name, msisdn: phone, dueDate });
      setName("");
      setPhone("+2547");
      setStatusNotice(null);
    } catch (err) {
      setStatusNotice(err instanceof Error ? err.message : "Invalid customer record");
    }
  };

  return (
    <div className="space-y-4">
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <h2 className="mb-1 text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
          {t.deniLedgerTitle}
        </h2>
        <p className="mb-4 text-xs text-[#475569]">{t.addCustomerDeniTitle}</p>

        <form onSubmit={handleSubmit} className="grid grid-cols-1 gap-3 sm:grid-cols-4">
          <input
            type="text"
            value={name}
            onChange={(e) => setName(e.target.value)}
            placeholder={t.customerName}
            className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-sm"
          />
          <input
            type="tel"
            value={phone}
            onChange={(e) => setPhone(e.target.value)}
            placeholder={t.customerPhone}
            className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-sm"
          />
          <input
            type="date"
            value={dueDate}
            onChange={(e) => setDueDate(e.target.value)}
            aria-label={t.dueDate}
            className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#F8FAFC] px-3 text-sm"
          />
          <button
            type="submit"
            className="min-h-[48px] rounded bg-[#1E3A8A] px-4 text-sm font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
          >
            {t.addTabCustomer}
          </button>
        </form>

        {statusNotice && (
          <div className="mt-3 rounded border border-[#CBD5E1] bg-[#FFFBEB] px-3 py-2 text-xs font-medium text-[#92400E]">
            {statusNotice}
          </div>
        )}
      </section>

      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="divide-y divide-[#CBD5E1]">
          {accounts.map((acc) => (
            <div
              key={acc.id}
              className="flex flex-col justify-between gap-3 py-3 sm:flex-row sm:items-center"
            >
              <div>
                <p className="text-sm font-semibold text-[#0F172A]">{acc.customerName}</p>
                <p className="shopy-tabular text-xs tabular-nums text-[#475569]">
                  {acc.msisdn} • {t.dueDate}: {acc.dueDate}
                  {acc.lastSmsReminderAt ? ` • SMS (${acc.lastSmsLocale?.toUpperCase()})` : ""}
                </p>
              </div>
              <div className="flex flex-wrap items-center gap-2">
                <span
                  className={
                    acc.balanceCents > 0
                      ? "shopy-tabular min-w-[110px] text-right text-base font-bold tabular-nums text-[#B45309]"
                      : "shopy-tabular min-w-[110px] text-right text-base font-bold tabular-nums text-[#047857]"
                  }
                >
                  {formatKesCents(acc.balanceCents)}
                </span>
                <button
                  type="button"
                  disabled={acc.balanceCents <= 0}
                  onClick={async () => {
                    await onSendSmsReminder(acc.id);
                    setStatusNotice(t.smsQueuedNotice);
                  }}
                  className="min-h-[48px] rounded border border-[#CBD5E1] bg-[#FFFFFF] px-3 text-xs font-semibold text-[#0F172A] hover:bg-[#F8FAFC] disabled:opacity-45"
                >
                  {t.sendSmsReminder}
                </button>
                <button
                  type="button"
                  disabled={acc.balanceCents <= 0}
                  onClick={() => onRecordRepayment(acc.id, Math.min(5_000, acc.balanceCents))}
                  className="min-h-[48px] rounded bg-[#047857] px-3 text-xs font-semibold text-[#FFFFFF] disabled:opacity-45"
                >
                  {t.recordRepayment}
                </button>
              </div>
            </div>
          ))}
        </div>
      </section>
    </div>
  );
}
