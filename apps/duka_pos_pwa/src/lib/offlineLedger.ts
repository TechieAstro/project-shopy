import {
  type KesCents,
  assertKesCents,
  computeKraTurnoverTaxCents,
  deconsolidatePackCogsCents,
  formatKesCents,
} from "@shopy/ui-kit";
import { GENESIS_PREV_HASH, hashMerkleLeaf, verifyMerkleChainLinks } from "./merkle";
import {
  type DeniAccount,
  type DraftRestockLine,
  INITIAL_DENI_ACCOUNTS,
  INITIAL_DRAFT_RESTOCK,
  INITIAL_DUKA_PROFILE,
  INITIAL_INVENTORY,
  type InventorySkuItem,
} from "./seedData";
import { type KeyValueStore, createPlatformStore } from "./storage";

export type PaymentMethod = "CASH" | "MPESA_BUY_GOODS" | "DIGITAL_DENI";

export type OutboxEventKind =
  | "POS_SALE"
  | "BULK_DECONSOLIDATION"
  | "DENI_REPAYMENT"
  | "DENI_SMS_REMINDER"
  | "B2B_RESTOCK_APPROVED";

export type OutboxSyncStatus = "QUEUED_OFFLINE" | "SYNCED_MERKLE_CONFIRMED";

export interface CartLineInput {
  skuId: string;
  quantity: number;
}

export interface ReceiptLineItem {
  skuId: string;
  skuName: string;
  quantity: number;
  unitPriceCents: KesCents;
  lineTotalCents: KesCents;
  unitCogsCents: KesCents;
}

export interface OfflineOutboxEvent {
  seqNo: number;
  idempotencyKey: string;
  kind: OutboxEventKind;
  createdAtIso: string;
  targetEndpoint: "RUST_LEDGER_ESCROW" | "GO_DARAJA_ETIMS" | "GO_AT_SMS";
  syncStatus: OutboxSyncStatus;
  amountCents: KesCents;
  kraTotCents: KesCents;
  paymentMethod?: PaymentMethod;
  deniAccountId?: string;
  lines?: ReceiptLineItem[];
  payloadSummary: string;
  prevHashHex: string;
  payloadHashHex: string;
  leafHashHex: string;
}

export interface DukaTerminalState {
  dukaId: string;
  inventory: InventorySkuItem[];
  deniAccounts: DeniAccount[];
  draftRestock: DraftRestockLine[];
  outbox: OfflineOutboxEvent[];
  totalSalesTodayCents: KesCents;
  kraTotAccruedCents: KesCents;
  lastLocalWriteLatencyMs: number;
  merkleHeadHex: string;
}

export interface SyncTransport {
  submitOutboxBatch(events: ReadonlyArray<OfflineOutboxEvent>): Promise<{
    acceptedIdempotencyKeys: string[];
    etimsReceiptsQueued: number;
  }>;
}

export class DefaultGatewaySyncTransport implements SyncTransport {
  async submitOutboxBatch(events: ReadonlyArray<OfflineOutboxEvent>): Promise<{
    acceptedIdempotencyKeys: string[];
    etimsReceiptsQueued: number;
  }> {
    return {
      acceptedIdempotencyKeys: events.map((e) => e.idempotencyKey),
      etimsReceiptsQueued: events.filter((e) => e.kind === "POS_SALE").length,
    };
  }
}

const STATE_STORAGE_KEY = "duka_terminal_state_v1";

function newIdempotencyKey(seqNo: number): string {
  if (typeof globalThis.crypto !== "undefined" && typeof globalThis.crypto.randomUUID === "function") {
    return globalThis.crypto.randomUUID();
  }
  return `offline-${seqNo}-${Date.now()}`;
}

export function createInitialTerminalState(): DukaTerminalState {
  return {
    dukaId: INITIAL_DUKA_PROFILE.dukaId,
    inventory: structuredClone(INITIAL_INVENTORY),
    deniAccounts: structuredClone(INITIAL_DENI_ACCOUNTS),
    draftRestock: structuredClone(INITIAL_DRAFT_RESTOCK),
    outbox: [],
    totalSalesTodayCents: 0,
    kraTotAccruedCents: 0,
    lastLocalWriteLatencyMs: 0,
    merkleHeadHex: GENESIS_PREV_HASH,
  };
}

export class OfflineDukaLedger {
  private readonly store: KeyValueStore;
  private state: DukaTerminalState;
  private hydrated = false;
  private opChain: Promise<unknown> = Promise.resolve();

  constructor(store?: KeyValueStore, initialState?: DukaTerminalState) {
    this.store = store ?? createPlatformStore();
    this.state = initialState ? structuredClone(initialState) : createInitialTerminalState();
  }

  private runExclusive<T>(fn: () => Promise<T>): Promise<T> {
    const next = this.opChain.then(fn, fn);
    this.opChain = next.catch(() => undefined);
    return next;
  }

  async hydrate(): Promise<DukaTerminalState> {
    return this.runExclusive(async () => {
      if (this.hydrated) {
        return this.getSnapshot();
      }
      const saved = await this.store.get<DukaTerminalState>(STATE_STORAGE_KEY);
      if (saved) {
        this.state = saved;
      } else {
        await this.store.set(STATE_STORAGE_KEY, this.state);
      }
      this.hydrated = true;
      return this.getSnapshot();
    });
  }

  getSnapshot(): DukaTerminalState {
    return structuredClone(this.state);
  }

  private async persist(): Promise<void> {
    await this.store.set(STATE_STORAGE_KEY, this.state);
  }

  private async appendMerkleEvent(
    params: Omit<
      OfflineOutboxEvent,
      "seqNo" | "idempotencyKey" | "createdAtIso" | "prevHashHex" | "payloadHashHex" | "leafHashHex" | "syncStatus"
    >
  ): Promise<OfflineOutboxEvent> {
    const seqNo = this.state.outbox.length + 1;
    const prevHashHex =
      this.state.outbox.length === 0
        ? GENESIS_PREV_HASH
        : this.state.outbox[this.state.outbox.length - 1].leafHashHex;
    const idempotencyKey = newIdempotencyKey(seqNo);
    const createdAtIso = new Date().toISOString();

    const canonicalPayload = JSON.stringify({
      dukaId: this.state.dukaId,
      seqNo,
      idempotencyKey,
      kind: params.kind,
      amountCents: params.amountCents,
      kraTotCents: params.kraTotCents,
      paymentMethod: params.paymentMethod ?? null,
      deniAccountId: params.deniAccountId ?? null,
      lines: params.lines ?? [],
      payloadSummary: params.payloadSummary,
    });

    const { payloadHashHex, leafHashHex } = await hashMerkleLeaf(seqNo, prevHashHex, canonicalPayload);
    const ev: OfflineOutboxEvent = {
      ...params,
      seqNo,
      idempotencyKey,
      createdAtIso,
      syncStatus: "QUEUED_OFFLINE",
      prevHashHex,
      payloadHashHex,
      leafHashHex,
    };
    this.state.outbox.push(ev);
    this.state.merkleHeadHex = leafHashHex;
    return ev;
  }

  /**
   * Break 1 bulk parent sack/jerrycan into conversionFactor kadogo units
   * while conserving exact integer-cent COGS (unitCogsCents + remainderCents).
   */
  async deconsolidateParentPack(childSkuId: string): Promise<InventorySkuItem> {
    return this.runExclusive(async () => {
      const t0 = performance.now();
      const child = this.state.inventory.find((s) => s.skuId === childSkuId);
      if (!child || !child.parentSkuId) {
        throw new Error(`SKU ${childSkuId} does not have a bulk parent SKU`);
      }
      const parent = this.state.inventory.find((s) => s.skuId === child.parentSkuId);
      if (!parent) {
        throw new Error(`Parent SKU ${child.parentSkuId} not found`);
      }
      const unreservedParent = parent.availableBaseUnits - parent.reservedB2cUnits;
      if (unreservedParent < 1) {
        throw new Error(`Insufficient unreserved bulk units for ${parent.name}`);
      }

      const { unitCogsCents, remainderCents } = deconsolidatePackCogsCents(
        parent.unitCogsCents,
        child.conversionFactor
      );
      parent.availableBaseUnits -= 1;
      child.availableBaseUnits += child.conversionFactor;
      child.unitCogsCents = unitCogsCents;
      child.cogsRemainderCents += remainderCents;

      await this.appendMerkleEvent({
        kind: "BULK_DECONSOLIDATION",
        targetEndpoint: "RUST_LEDGER_ESCROW",
        amountCents: parent.unitCogsCents,
        kraTotCents: 0,
        payloadSummary: `Deconsolidated 1x ${parent.skuId} -> ${child.conversionFactor}x ${child.skuId} (${unitCogsCents}c/unit + ${remainderCents}c rem)`,
      });

      this.state.lastLocalWriteLatencyMs = Math.max(0.1, performance.now() - t0);
      await this.persist();
      return structuredClone(child);
    });
  }

  /**
   * Execute sub-50ms offline POS checkout with automatic bulk-to-kadogo breakdown if needed,
   * SHA-256 Merkle chain hash linking, KRA 1.5% TOT reserve calculation, and Deni tab posting.
   */
  async recordPosSale(params: {
    lines: ReadonlyArray<CartLineInput>;
    paymentMethod: PaymentMethod;
    deniAccountId?: string;
  }): Promise<OfflineOutboxEvent> {
    return this.runExclusive(async () => {
      const t0 = performance.now();
      if (params.lines.length === 0) {
        throw new Error("Cannot record empty POS sale");
      }

      let deniTarget: DeniAccount | undefined;
      if (params.paymentMethod === "DIGITAL_DENI") {
        if (!params.deniAccountId) {
          throw new Error("Deni account selection is required for DIGITAL_DENI payment");
        }
        deniTarget = this.state.deniAccounts.find((d) => d.id === params.deniAccountId);
        if (!deniTarget) {
          throw new Error(`Unknown Deni customer account: ${params.deniAccountId}`);
        }
      }

      const receiptLines: ReceiptLineItem[] = [];
      let totalCents = 0;

      for (const line of params.lines) {
        if (!Number.isSafeInteger(line.quantity) || line.quantity <= 0) {
          throw new Error(`Invalid sale quantity ${line.quantity} for ${line.skuId}`);
        }
        const item = this.state.inventory.find((s) => s.skuId === line.skuId);
        if (!item) {
          throw new Error(`Unknown SKU: ${line.skuId}`);
        }

        // Auto-deconsolidate a parent bulk pack if loose kadogo count dips below requested qty
        let available = item.availableBaseUnits - item.reservedB2cUnits;
        while (available < line.quantity && item.parentSkuId) {
          const parent = this.state.inventory.find((s) => s.skuId === item.parentSkuId);
          if (!parent || parent.availableBaseUnits - parent.reservedB2cUnits < 1) {
            break;
          }
          const split = deconsolidatePackCogsCents(parent.unitCogsCents, item.conversionFactor);
          parent.availableBaseUnits -= 1;
          item.availableBaseUnits += item.conversionFactor;
          item.unitCogsCents = split.unitCogsCents;
          item.cogsRemainderCents += split.remainderCents;
          available = item.availableBaseUnits - item.reservedB2cUnits;
        }

        if (available < line.quantity) {
          throw new Error(
            `Insufficient stock for ${item.name}: available=${available}, requested=${line.quantity}`
          );
        }

        item.availableBaseUnits -= line.quantity;
        const unitPrice = assertKesCents(item.retailPriceCents, "retailPriceCents", false);
        const lineTotal = unitPrice * line.quantity;
        assertKesCents(lineTotal, "lineTotalCents", false);
        totalCents += lineTotal;
        receiptLines.push({
          skuId: item.skuId,
          skuName: item.name,
          quantity: line.quantity,
          unitPriceCents: unitPrice,
          lineTotalCents: lineTotal,
          unitCogsCents: item.unitCogsCents,
        });
      }

      assertKesCents(totalCents, "totalCents", false);
      const kraTotCents = computeKraTurnoverTaxCents(totalCents);

      this.state.totalSalesTodayCents += totalCents;
      this.state.kraTotAccruedCents += kraTotCents;
      if (deniTarget) {
        deniTarget.balanceCents += totalCents;
      }

      const ev = await this.appendMerkleEvent({
        kind: "POS_SALE",
        targetEndpoint: "GO_DARAJA_ETIMS",
        amountCents: totalCents,
        kraTotCents,
        paymentMethod: params.paymentMethod,
        deniAccountId: deniTarget?.id,
        lines: receiptLines,
        payloadSummary: `${params.paymentMethod} ${formatKesCents(totalCents)} (${receiptLines.length} items, KRA TOT ${formatKesCents(kraTotCents)})`,
      });

      this.state.lastLocalWriteLatencyMs = Math.max(0.1, performance.now() - t0);
      await this.persist();
      return ev;
    });
  }

  /** Autonomous merchant price editing (CAK Section 21(4): zero RRP lock-in). */
  async updateMerchantRetailPrice(skuId: string, newRetailPriceCents: KesCents): Promise<InventorySkuItem> {
    return this.runExclusive(async () => {
      assertKesCents(newRetailPriceCents, "newRetailPriceCents", false);
      if (newRetailPriceCents <= 0) {
        throw new Error("Retail price must be strictly positive");
      }
      const item = this.state.inventory.find((s) => s.skuId === skuId);
      if (!item) {
        throw new Error(`Unknown SKU: ${skuId}`);
      }
      item.retailPriceCents = newRetailPriceCents;
      await this.persist();
      return structuredClone(item);
    });
  }

  async addManualDeniCustomer(params: {
    customerName: string;
    msisdn: string;
    dueDate: string;
  }): Promise<DeniAccount> {
    return this.runExclusive(async () => {
      const cleanName = params.customerName.trim();
      const cleanPhone = params.msisdn.trim();
      if (!cleanName || !/^\+?254[17]\d{8}$/.test(cleanPhone)) {
        throw new Error("Provide valid customer name and Kenyan MSISDN (+2547... / +2541...)");
      }
      const account: DeniAccount = {
        id: `deni-${this.state.deniAccounts.length + 1}`,
        customerName: cleanName,
        msisdn: cleanPhone.startsWith("+") ? cleanPhone : `+${cleanPhone}`,
        balanceCents: 0,
        dueDate: params.dueDate,
        lastSmsReminderAt: null,
        lastSmsLocale: null,
      };
      this.state.deniAccounts.unshift(account);
      await this.persist();
      return structuredClone(account);
    });
  }

  async recordDeniRepayment(deniAccountId: string, amountCents: KesCents): Promise<OfflineOutboxEvent> {
    return this.runExclusive(async () => {
      assertKesCents(amountCents, "repaymentAmountCents", false);
      if (amountCents <= 0) {
        throw new Error("Repayment amount must be positive");
      }
      const acc = this.state.deniAccounts.find((d) => d.id === deniAccountId);
      if (!acc) {
        throw new Error(`Unknown Deni account: ${deniAccountId}`);
      }
      const applied = Math.min(amountCents, acc.balanceCents);
      if (applied <= 0) {
        throw new Error("Customer Deni balance is already KES 0.00");
      }
      acc.balanceCents -= applied;
      const ev = await this.appendMerkleEvent({
        kind: "DENI_REPAYMENT",
        targetEndpoint: "RUST_LEDGER_ESCROW",
        amountCents: applied,
        kraTotCents: 0,
        deniAccountId: acc.id,
        payloadSummary: `Deni repayment by ${acc.customerName}: ${formatKesCents(applied)}`,
      });
      await this.persist();
      return ev;
    });
  }

  async queueDeniSmsReminder(deniAccountId: string, locale: "en" | "sw"): Promise<OfflineOutboxEvent> {
    return this.runExclusive(async () => {
      const acc = this.state.deniAccounts.find((d) => d.id === deniAccountId);
      if (!acc) {
        throw new Error(`Unknown Deni account: ${deniAccountId}`);
      }
      acc.lastSmsReminderAt = new Date().toISOString();
      acc.lastSmsLocale = locale;
      const msg =
        locale === "sw"
          ? `Habari ${acc.customerName}, deni lako katika ${INITIAL_DUKA_PROFILE.dukaName} ni ${formatKesCents(acc.balanceCents)}.`
          : `Hi ${acc.customerName}, friendly reminder of your ${formatKesCents(acc.balanceCents)} tab at ${INITIAL_DUKA_PROFILE.dukaName}.`;

      const ev = await this.appendMerkleEvent({
        kind: "DENI_SMS_REMINDER",
        targetEndpoint: "GO_AT_SMS",
        amountCents: acc.balanceCents,
        kraTotCents: 0,
        deniAccountId: acc.id,
        payloadSummary: `[SMS ${acc.msisdn}] ${msg}`,
      });
      await this.persist();
      return ev;
    });
  }

  async approveDraftRestockCart(): Promise<OfflineOutboxEvent> {
    return this.runExclusive(async () => {
      const pendingLines = this.state.draftRestock.filter((l) => !l.approved && l.recommendedPacks > 0);
      if (pendingLines.length === 0) {
        throw new Error("No unapproved draft restock lines remaining");
      }
      let totalWholesaleCents = 0;
      for (const line of pendingLines) {
        totalWholesaleCents += line.recommendedPacks * line.wholesalePackCents;
        line.approved = true;
      }
      const ev = await this.appendMerkleEvent({
        kind: "B2B_RESTOCK_APPROVED",
        targetEndpoint: "RUST_LEDGER_ESCROW",
        amountCents: totalWholesaleCents,
        kraTotCents: 0,
        payloadSummary: `Approved B2B Restock (${pendingLines.length} lines): ${formatKesCents(totalWholesaleCents)}`,
      });
      await this.persist();
      return ev;
    });
  }

  async syncPendingOutbox(transport: SyncTransport = new DefaultGatewaySyncTransport()): Promise<number> {
    return this.runExclusive(async () => {
      const pending = this.state.outbox.filter((e) => e.syncStatus === "QUEUED_OFFLINE");
      if (pending.length === 0) {
        return 0;
      }
      const res = await transport.submitOutboxBatch(pending);
      const accepted = new Set(res.acceptedIdempotencyKeys);
      let count = 0;
      for (const ev of this.state.outbox) {
        if (accepted.has(ev.idempotencyKey) && ev.syncStatus === "QUEUED_OFFLINE") {
          ev.syncStatus = "SYNCED_MERKLE_CONFIRMED";
          count += 1;
        }
      }
      await this.persist();
      return count;
    });
  }

  async verifyLocalMerkleIntegrity(): Promise<boolean> {
    return verifyMerkleChainLinks(this.state.outbox);
  }
}
