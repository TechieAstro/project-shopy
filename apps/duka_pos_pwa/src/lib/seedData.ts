import type { KesCents } from "@shopy/ui-kit";

export interface InventorySkuItem {
  skuId: string;
  gtin: string;
  name: string;
  nameSw: string;
  isBulkParent: boolean;
  parentSkuId: string | null;
  conversionFactor: number; // e.g., 100 kadogo scoops per 50kg sack
  quickKadogoCents: KesCents | null; // 1000, 2000, 5000 for 1-handed quick keys
  availableBaseUnits: number;
  reservedB2cUnits: number;
  lowStockThresholdUnits: number;
  unitCogsCents: KesCents;
  cogsRemainderCents: KesCents;
  retailPriceCents: KesCents;
  nonBindingRrpCents: KesCents; // Strictly non-binding per CAK Sec 21(4)
  expiryDate: string;
}

export interface DeniAccount {
  id: string;
  customerName: string;
  msisdn: string;
  balanceCents: KesCents;
  dueDate: string;
  lastSmsReminderAt: string | null;
  lastSmsLocale: "en" | "sw" | null;
}

export interface DraftRestockLine {
  orderSkuId: string;
  childSkuId: string;
  skuName: string;
  recommendedPacks: number;
  wholesalePackCents: KesCents;
  nonBindingRrpUnitCents: KesCents;
  stockoutProb48hPct: number;
  safetyStockUnits: number;
  approved: boolean;
}

export const INITIAL_DUKA_PROFILE = {
  dukaId: "duka-zim-001",
  dukaName: "Kwa Mama Njeri Enterprises",
  wardName: "Zimmerman Ward, Nairobi",
  plusCode: "6GCRQWH8+4M",
  mpesaTill: "5582910",
  etimsSerial: "KRA-ETIMS-ZIM-0142",
  hardwareTier: "SHOPY Pro Anchor (12V Mini-UPS)",
} as const;

export const INITIAL_INVENTORY: InventorySkuItem[] = [
  {
    skuId: "sku-sugar-50kg",
    gtin: "6161100100501",
    name: "Kabras Brown Sugar 50kg Sack",
    nameSw: "Sukari ya Kabras Gunia 50kg",
    isBulkParent: true,
    parentSkuId: null,
    conversionFactor: 1,
    quickKadogoCents: null,
    availableBaseUnits: 4,
    reservedB2cUnits: 0,
    lowStockThresholdUnits: 2,
    unitCogsCents: 650_000, // KES 6,500.00
    cogsRemainderCents: 0,
    retailPriceCents: 710_000,
    nonBindingRrpCents: 700_000,
    expiryDate: "2027-06-30",
  },
  {
    skuId: "sku-sugar-kadogo-50",
    gtin: "6161100100509",
    name: "Sugar Kadogo Pack (KES 50 Scoop)",
    nameSw: "Sukari Kadogo (Kipimo cha KES 50)",
    isBulkParent: false,
    parentSkuId: "sku-sugar-50kg",
    conversionFactor: 150,
    quickKadogoCents: 5_000,
    availableBaseUnits: 42,
    reservedB2cUnits: 4,
    lowStockThresholdUnits: 25,
    unitCogsCents: 4_333,
    cogsRemainderCents: 50,
    retailPriceCents: 5_000,
    nonBindingRrpCents: 5_000,
    expiryDate: "2027-06-30",
  },
  {
    skuId: "sku-oil-20l",
    gtin: "6161100200202",
    name: "FreshFri Cooking Oil 20L Jerrycan",
    nameSw: "Mafuta ya FreshFri Mtungi 20L",
    isBulkParent: true,
    parentSkuId: null,
    conversionFactor: 1,
    quickKadogoCents: null,
    availableBaseUnits: 3,
    reservedB2cUnits: 0,
    lowStockThresholdUnits: 2,
    unitCogsCents: 440_000,
    cogsRemainderCents: 0,
    retailPriceCents: 510_000,
    nonBindingRrpCents: 500_000,
    expiryDate: "2027-04-15",
  },
  {
    skuId: "sku-oil-kadogo-20",
    gtin: "6161100200208",
    name: "Cooking Oil Kadogo (KES 20 Measure)",
    nameSw: "Mafuta ya Kupika Kadogo (KES 20)",
    isBulkParent: false,
    parentSkuId: "sku-oil-20l",
    conversionFactor: 280,
    quickKadogoCents: 2_000,
    availableBaseUnits: 18,
    reservedB2cUnits: 2,
    lowStockThresholdUnits: 30,
    unitCogsCents: 1_571,
    cogsRemainderCents: 120,
    retailPriceCents: 2_000,
    nonBindingRrpCents: 2_000,
    expiryDate: "2027-04-15",
  },
  {
    skuId: "sku-detergent-kadogo-10",
    gtin: "6161100300105",
    name: "Omo MultiActive Sachet (KES 10 Kadogo)",
    nameSw: "Sabuni ya Omo Pakiti (KES 10 Kadogo)",
    isBulkParent: false,
    parentSkuId: null,
    conversionFactor: 1,
    quickKadogoCents: 1_000,
    availableBaseUnits: 64,
    reservedB2cUnits: 0,
    lowStockThresholdUnits: 20,
    unitCogsCents: 780,
    cogsRemainderCents: 0,
    retailPriceCents: 1_000,
    nonBindingRrpCents: 1_000,
    expiryDate: "2027-12-31",
  },
  {
    skuId: "sku-unga-2kg",
    gtin: "6164000112203",
    name: "Pembe Fortified Maize Meal 2kg",
    nameSw: "Unga wa Pembe 2kg",
    isBulkParent: false,
    parentSkuId: null,
    conversionFactor: 1,
    quickKadogoCents: null,
    availableBaseUnits: 28,
    reservedB2cUnits: 2,
    lowStockThresholdUnits: 12,
    unitCogsCents: 14_000,
    cogsRemainderCents: 0,
    retailPriceCents: 16_500,
    nonBindingRrpCents: 17_000,
    expiryDate: "2027-02-28",
  },
  {
    skuId: "sku-milk-500ml",
    gtin: "6164000229901",
    name: "Brookside Fresh Milk 500ml",
    nameSw: "Maziwa ya Brookside 500ml",
    isBulkParent: false,
    parentSkuId: null,
    conversionFactor: 1,
    quickKadogoCents: null,
    availableBaseUnits: 19,
    reservedB2cUnits: 3,
    lowStockThresholdUnits: 15,
    unitCogsCents: 5_000,
    cogsRemainderCents: 0,
    retailPriceCents: 6_200,
    nonBindingRrpCents: 6_000,
    expiryDate: "2026-12-10",
  },
];

export const INITIAL_DENI_ACCOUNTS: DeniAccount[] = [
  {
    id: "deni-001",
    customerName: "Wanjiku Mwangi",
    msisdn: "+254712345678",
    balanceCents: 35_000, // KES 350.00
    dueDate: "2026-12-05",
    lastSmsReminderAt: null,
    lastSmsLocale: null,
  },
  {
    id: "deni-002",
    customerName: "Otieno Omondi",
    msisdn: "+254722987654",
    balanceCents: 12_000, // KES 120.00
    dueDate: "2026-12-02",
    lastSmsReminderAt: "2026-11-30T17:15:00Z",
    lastSmsLocale: "sw",
  },
];

export const INITIAL_DRAFT_RESTOCK: DraftRestockLine[] = [
  {
    orderSkuId: "sku-oil-20l",
    childSkuId: "sku-oil-kadogo-20",
    skuName: "FreshFri Cooking Oil 20L Jerrycan",
    recommendedPacks: 2,
    wholesalePackCents: 440_000,
    nonBindingRrpUnitCents: 500_000,
    stockoutProb48hPct: 68,
    safetyStockUnits: 36,
    approved: false,
  },
  {
    orderSkuId: "sku-sugar-50kg",
    childSkuId: "sku-sugar-kadogo-50",
    skuName: "Kabras Brown Sugar 50kg Sack",
    recommendedPacks: 1,
    wholesalePackCents: 650_000,
    nonBindingRrpUnitCents: 700_000,
    stockoutProb48hPct: 44,
    safetyStockUnits: 28,
    approved: false,
  },
];
