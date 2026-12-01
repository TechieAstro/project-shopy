import { type KesCents, assertKesCents } from "@shopy/ui-kit";
import type { ProducerConsoleState, ProducerSkuItem, SupplyTrack } from "./types";

export class ProducerCakViolationError extends Error {
  constructor(message: string) {
    super(message);
    this.name = "ProducerCakViolationError";
  }
}

export function updateProducerSkuPricing(
  state: ProducerConsoleState,
  params: {
    skuId: string;
    newWholesalePackCents: KesCents;
    newNonBindingRrpUnitCents: KesCents;
    enforceRetailPriceLock?: boolean;
    demoteNonCompliantDukas?: boolean;
  }
): ProducerConsoleState {
  if (params.enforceRetailPriceLock || params.demoteNonCompliantDukas) {
    throw new ProducerCakViolationError(
      "CAK Section 21(4) Antitrust Violation: Resale Price Maintenance (RPM) and punitive merchant filtering are strictly forbidden."
    );
  }
  assertKesCents(params.newWholesalePackCents, "newWholesalePackCents", false);
  assertKesCents(params.newNonBindingRrpUnitCents, "newNonBindingRrpUnitCents", false);
  if (params.newWholesalePackCents <= 0 || params.newNonBindingRrpUnitCents <= 0) {
    throw new Error("Wholesale and non-binding RRP cents must be positive");
  }

  const next = structuredClone(state);
  const sku = next.skus.find((s) => s.skuId === params.skuId);
  if (!sku) {
    throw new Error(`Unknown SKU: ${params.skuId}`);
  }
  sku.baseWholesalePackCents = params.newWholesalePackCents;
  if (sku.wholesaleTiers.length > 0) {
    sku.wholesaleTiers[0].packWholesaleCents = params.newWholesalePackCents;
  }
  sku.nonBindingRrpUnitCents = params.newNonBindingRrpUnitCents;
  return next;
}

export function switchSkuSupplyTrack(
  state: ProducerConsoleState,
  params: {
    skuId: string;
    track: SupplyTrack;
    distributorPartnerId?: string | null;
    distributorTerritory?: string | null;
  }
): ProducerConsoleState {
  const next = structuredClone(state);
  const sku = next.skus.find((s) => s.skuId === params.skuId);
  if (!sku) {
    throw new Error(`Unknown SKU: ${params.skuId}`);
  }
  if (params.track === "AUTHORIZED_DISTRIBUTOR_API" && !params.distributorPartnerId?.trim()) {
    throw new Error("Authorized Regional Distributor track requires a verified distributorPartnerId");
  }
  sku.supplyTrack = params.track;
  sku.distributorPartnerId =
    params.track === "AUTHORIZED_DISTRIBUTOR_API"
      ? params.distributorPartnerId?.trim() ?? null
      : null;
  sku.distributorTerritory =
    params.track === "AUTHORIZED_DISTRIBUTOR_API"
      ? params.distributorTerritory?.trim() || "Assigned Regional Territory"
      : null;
  return next;
}

export function routeDualTrackB2bOrder(
  state: ProducerConsoleState,
  orderId: string
): ProducerConsoleState {
  const next = structuredClone(state);
  const ord = next.pendingOrders.find((o) => o.orderId === orderId);
  if (!ord) {
    throw new Error(`Unknown pending B2B order: ${orderId}`);
  }
  const sku: ProducerSkuItem | undefined = next.skus.find((s) => s.skuId === ord.skuId);
  const effectiveTrack = sku ? sku.supplyTrack : ord.supplyTrack;
  ord.supplyTrack = effectiveTrack;
  ord.status =
    effectiveTrack === "DIRECT_FACTORY_GATE"
      ? "ROUTED_TRACK_A_DEPOT"
      : "ROUTED_TRACK_B_DISTRIBUTOR";
  ord.targetFulfillmentNode =
    effectiveTrack === "DIRECT_FACTORY_GATE"
      ? "Factory-Gate Direct Milk-Run Depot"
      : `${sku?.distributorPartnerId ?? "Authorized Distributor"} API (${sku?.distributorTerritory ?? "Ward Territory"})`;
  return next;
}

export function reconcileB2bSettlementTotals(state: ProducerConsoleState): {
  settledCents: KesCents;
  scheduledT1Cents: KesCents;
  closedLoopCreditFundedCents: KesCents;
  exactBalanceValid: boolean;
} {
  let settledCents = 0;
  let scheduledT1Cents = 0;
  let closedLoopCreditFundedCents = 0;
  let exactBalanceValid = true;

  for (const s of state.settlements) {
    assertKesCents(s.grossInvoiceCents, "grossInvoiceCents", false);
    assertKesCents(s.platformFeeCents, "platformFeeCents", false);
    assertKesCents(s.netProducerPayoutCents, "netProducerPayoutCents", false);
    if (s.grossInvoiceCents - s.platformFeeCents !== s.netProducerPayoutCents) {
      exactBalanceValid = false;
    }
    if (s.status === "SETTLED") {
      settledCents += s.netProducerPayoutCents;
    } else {
      scheduledT1Cents += s.netProducerPayoutCents;
    }
    if (s.fundingSource === "CLOSED_LOOP_INVENTORY_CREDIT") {
      closedLoopCreditFundedCents += s.grossInvoiceCents;
    }
  }

  return {
    settledCents,
    scheduledT1Cents,
    closedLoopCreditFundedCents,
    exactBalanceValid,
  };
}
