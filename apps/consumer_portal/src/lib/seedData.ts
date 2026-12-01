import type { ConsumerAddress, CatalogProductListing } from "./types";

export const KENYAN_LANDMARK_PRESETS: readonly string[] = [
  "Zimmerman Base",
  "Canopy Stage",
  "Mirema Junction",
  "Kamiti Corner",
] as const;

export const INITIAL_CONSUMER_ADDRESS: ConsumerAddress = {
  plusCode: "6GCRQWH8+2F",
  landmark: "Zimmerman Base",
  wardName: "Zimmerman Ward, Nairobi",
  msisdn: "+254712345678",
};

export const INITIAL_CATALOG_LISTINGS: CatalogProductListing[] = [
  {
    skuId: "sku-unga-2kg",
    gtin: "6164000112203",
    name: "Pembe Fortified Maize Meal 2kg",
    nameSw: "Unga wa Pembe 2kg",
    packMeasure: "2kg Bale Pack",
    nonBindingRrpCents: 17_000, // KES 170.00
    batchCode: "BATCH-PMB-2610-Z3",
    kebsPermit: "KEBS-SM-10442",
    acaProvenanceVerified: true,
    expiryDate: "2027-02-28",
    offers: [
      {
        dukaId: "duka-zim-001",
        dukaName: "Kwa Mama Njeri Enterprises",
        dukaPlusCode: "6GCRQWH8+4M",
        distanceMeters: 310,
        fulfillmentSlaPct: 98.4,
        priceCents: 15_200, // KES 152.00 (10.6% savings below RRP)
        availableUnits: 26,
      },
      {
        dukaId: "duka-zim-014",
        dukaName: "Tropicana Corner Duka",
        dukaPlusCode: "6GCRQWH9+9P",
        distanceMeters: 640,
        fulfillmentSlaPct: 95.1,
        priceCents: 16_000, // KES 160.00
        availableUnits: 19,
      },
      {
        dukaId: "duka-zim-027",
        dukaName: "Kamiti Stage Stores",
        dukaPlusCode: "6GCRQWJ7+2V",
        distanceMeters: 1180,
        fulfillmentSlaPct: 91.8,
        priceCents: 17_500, // KES 175.00
        availableUnits: 11,
      },
    ],
  },
  {
    skuId: "sku-sugar-kadogo-50",
    gtin: "6161100100509",
    name: "Kabras Sugar Kadogo (500g Scoop)",
    nameSw: "Sukari ya Kabras Kadogo (500g)",
    packMeasure: "500g Hygienic Pack",
    nonBindingRrpCents: 5_000, // KES 50.00
    batchCode: "BATCH-KAB-2611-A",
    kebsPermit: "KEBS-SM-44109",
    acaProvenanceVerified: true,
    expiryDate: "2027-06-30",
    offers: [
      {
        dukaId: "duka-zim-001",
        dukaName: "Kwa Mama Njeri Enterprises",
        dukaPlusCode: "6GCRQWH8+4M",
        distanceMeters: 310,
        fulfillmentSlaPct: 98.4,
        priceCents: 4_800,
        availableUnits: 38,
      },
      {
        dukaId: "duka-zim-042",
        dukaName: "Mirema Drive Provisions",
        dukaPlusCode: "6GCRQWG9+7X",
        distanceMeters: 890,
        fulfillmentSlaPct: 96.7,
        priceCents: 5_000,
        availableUnits: 22,
      },
    ],
  },
  {
    skuId: "sku-oil-kadogo-20",
    gtin: "6161100200208",
    name: "FreshFri Cooking Oil (100ml Kadogo)",
    nameSw: "Mafuta ya FreshFri (100ml Kadogo)",
    packMeasure: "100ml Sealed Cup",
    nonBindingRrpCents: 2_000, // KES 20.00
    batchCode: "BATCH-FRF-2611-K8",
    kebsPermit: "KEBS-SM-90812",
    acaProvenanceVerified: true,
    expiryDate: "2027-04-15",
    offers: [
      {
        dukaId: "duka-zim-014",
        dukaName: "Tropicana Corner Duka",
        dukaPlusCode: "6GCRQWH9+9P",
        distanceMeters: 640,
        fulfillmentSlaPct: 95.1,
        priceCents: 1_900,
        availableUnits: 44,
      },
      {
        dukaId: "duka-zim-001",
        dukaName: "Kwa Mama Njeri Enterprises",
        dukaPlusCode: "6GCRQWH8+4M",
        distanceMeters: 310,
        fulfillmentSlaPct: 98.4,
        priceCents: 2_000,
        availableUnits: 16,
      },
    ],
  },
  {
    skuId: "sku-milk-500ml",
    gtin: "6164000229901",
    name: "Brookside Fresh Milk 500ml",
    nameSw: "Maziwa ya Brookside 500ml",
    packMeasure: "500ml ESL Pouch",
    nonBindingRrpCents: 6_000, // KES 60.00
    batchCode: "BATCH-BRK-2611-M1",
    kebsPermit: "KEBS-SM-30119",
    acaProvenanceVerified: true,
    expiryDate: "2026-12-10",
    offers: [
      {
        dukaId: "duka-zim-042",
        dukaName: "Mirema Drive Provisions",
        dukaPlusCode: "6GCRQWG9+7X",
        distanceMeters: 890,
        fulfillmentSlaPct: 96.7,
        priceCents: 5_800,
        availableUnits: 29,
      },
      {
        dukaId: "duka-zim-001",
        dukaName: "Kwa Mama Njeri Enterprises",
        dukaPlusCode: "6GCRQWH8+4M",
        distanceMeters: 310,
        fulfillmentSlaPct: 98.4,
        priceCents: 6_200,
        availableUnits: 16,
      },
    ],
  },
];
