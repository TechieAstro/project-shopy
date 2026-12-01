import type { ControlTowerState } from "./types";

export const BASE_NOW_MS = 1_796_120_000_000;

export function createInitialControlTowerState(nowMs: number = BASE_NOW_MS): ControlTowerState {
  return {
    dukas: [
      {
        dukaId: "duka-zim-001",
        name: "Kwa Mama Njeri Enterprises",
        plusCode: "6GCRQWH8+4M",
        zoneLabel: "Base Road North",
        gridX: 28,
        gridY: 32,
        slaScorePct: 98.4,
        isProAnchor: true,
        activeQueueOrders: 3,
      },
      {
        dukaId: "duka-zim-014",
        name: "Tropicana Corner Duka",
        plusCode: "6GCRQWH9+9P",
        zoneLabel: "Canopy Market",
        gridX: 54,
        gridY: 46,
        slaScorePct: 95.1,
        isProAnchor: true,
        activeQueueOrders: 2,
      },
      {
        dukaId: "duka-zim-027",
        name: "Kamiti Stage Stores",
        plusCode: "6GCRQWJ7+2V",
        zoneLabel: "Kamiti Junction",
        gridX: 76,
        gridY: 28,
        slaScorePct: 91.8,
        isProAnchor: false,
        activeQueueOrders: 1,
      },
      {
        dukaId: "duka-zim-042",
        name: "Mirema Drive Provisions",
        plusCode: "6GCRQWG9+7X",
        zoneLabel: "Mirema Drive",
        gridX: 40,
        gridY: 72,
        slaScorePct: 96.7,
        isProAnchor: true,
        activeQueueOrders: 2,
      },
    ],
    swapStations: [
      {
        stationId: "swap-spiro-01",
        name: "Spiro Swap Kiosk — Canopy Stage",
        oemSupported: "SPIRO_SWAP",
        plusCode: "6GCRQWH8+8R",
        gridX: 48,
        gridY: 40,
        chargedPacksAvailable: 14,
      },
      {
        stationId: "swap-roam-02",
        name: "Roam Hub — Mirema Junction",
        oemSupported: "ROAM_DUAL",
        plusCode: "6GCRQWG8+5C",
        gridX: 24,
        gridY: 66,
        chargedPacksAvailable: 8,
      },
    ],
    riders: [
      {
        riderId: "ev-rider-01",
        riderName: "Brian Kiprop",
        oemType: "SPIRO_SWAP",
        batterySocPct: 64,
        payloadKg: 112,
        volumeLiters: 38,
        gridX: 34,
        gridY: 36,
        activeBatchId: "wave-zim-101",
        lastHeartbeatIso: "2026-12-01T16:45:10+03:00",
      },
      {
        riderId: "ev-rider-02",
        riderName: "Amina Hassan",
        oemType: "ROAM_DUAL",
        batterySocPct: 16, // < 18% minimum return reserve -> MUST alert and block new assignment
        payloadKg: 42,
        volumeLiters: 18,
        gridX: 62,
        gridY: 58,
        activeBatchId: null,
        lastHeartbeatIso: "2026-12-01T16:45:05+03:00",
      },
      {
        riderId: "ev-rider-03",
        riderName: "Samuel Mutua",
        oemType: "SPIRO_SWAP",
        batterySocPct: 21, // Borderline low reserve (between 18% and 25%)
        payloadKg: 184,
        volumeLiters: 54,
        gridX: 72,
        gridY: 34,
        activeBatchId: null,
        lastHeartbeatIso: "2026-12-01T16:45:12+03:00",
      },
    ],
    waves: [
      {
        batchId: "wave-zim-101",
        zoneName: "Zimmerman Loop North",
        windowEndsAtMs: nowMs + 12 * 60_000,
        geofenceRadiusMeters: 1450,
        assignedRiderId: "ev-rider-01",
        status: "READY_MTAA_WAVE",
        overrideReason: null,
        orders: [
          {
            orderId: "b2c-9001",
            dukaId: "duka-zim-001",
            consumerPlusCode: "6GCRQWH8+2F",
            basketCents: 18_500, // KES 185.00 (< 250 -> solo blocked)
            soloBlockedSub250: true,
          },
          {
            orderId: "b2c-9002",
            dukaId: "duka-zim-001",
            consumerPlusCode: "6GCRQWH8+9J",
            basketCents: 12_000, // KES 120.00 (< 250 -> solo blocked)
            soloBlockedSub250: true,
          },
          {
            orderId: "b2c-9003",
            dukaId: "duka-zim-014",
            consumerPlusCode: "6GCRQWH9+3K",
            basketCents: 31_000, // KES 310.00
            soloBlockedSub250: false,
          },
        ],
      },
      {
        batchId: "wave-zim-102",
        zoneName: "Mirema West Sub-250 Pool",
        windowEndsAtMs: nowMs + 22 * 60_000,
        geofenceRadiusMeters: 1600,
        assignedRiderId: null,
        status: "SOLO_BLOCKED",
        overrideReason: null,
        orders: [
          {
            orderId: "b2c-9004",
            dukaId: "duka-zim-042",
            consumerPlusCode: "6GCRQWG9+4Q",
            basketCents: 14_000, // KES 140.00 (< KES 250.00, only 2 drops in pool -> blocked)
            soloBlockedSub250: true,
          },
          {
            orderId: "b2c-9005",
            dukaId: "duka-zim-042",
            consumerPlusCode: "6GCRQWG8+9T",
            basketCents: 21_000, // KES 210.00 (< KES 250.00)
            soloBlockedSub250: true,
          },
        ],
      },
    ],
    hitlQueue: [
      {
        ticketId: "hitl-cr-401",
        dukaId: "duka-zim-027",
        dukaName: "Kamiti Stage Stores",
        linkedB2bOrderId: "b2b-restock-781",
        verified14dCogsCents: 8_000_000, // KES 80,000.00
        requestedPrincipalCents: 3_600_000, // KES 36,000.00
        recommendedCeilingCents: 3_200_000, // KES 32,000.00 (40% cap)
        capBps: 4_000,
        cashDisbursementCents: 0,
        predictedPdPct: 16.4,
        baseLogOdds: -1.85,
        predictedLogOdds: -1.63,
        shapFactors: [
          {
            feature: "deni_overdue_30d_bps",
            code: "DENI_OVERDUE_ELEVATED",
            shapLogOdds: 0.48,
            reasonEn: "Share of customer deni balances overdue beyond 30 days ties up working capital.",
            reasonSw: "Sehemu ya madeni ya wateja yaliyochelewa zaidi ya siku 30 inabana mtaji wa duka.",
          },
          {
            feature: "stockout_events_14d",
            code: "FREQUENT_STOCKOUTS",
            shapLogOdds: 0.31,
            reasonEn: "3 core-SKU stockout interruptions over 14 days depressed capture.",
            reasonSw: "Kukwama mara 3 kwa stoo ya bidhaa muhimu katika siku 14 kumepunguza mauzo.",
          },
          {
            feature: "pos_scans_per_day",
            code: "POS_VELOCITY_STRONG",
            shapLogOdds: -0.39,
            reasonEn: "Consistent daily verified POS barcode scans support working-capital turn.",
            reasonSw: "Kasi thabiti ya skani ya mauzo kwenye POS inaunga mkono urejeshaji wa mkopo.",
          },
          {
            feature: "b2b_on_time_settlement_bps",
            code: "B2B_SETTLEMENT_RELIABLE",
            shapLogOdds: -0.18,
            reasonEn: "On-time historical M-PESA B2B settlements reduce default probability.",
            reasonSw: "Historia nzuri ya kulipa ankara za stoo kwa wakati inapunguza hatari.",
          },
        ],
        summaryEn:
          "Borderline risk score (PD=16.4%) routed to 24-hour ODPC Section 35 review. Zero cash loan; 100% producer B2B settlement.",
        summarySw:
          "Alama ya hatari iko katikati (PD=16.4%); ombi limepelekwa kwa mhakiki wa saa 24 chini ya ODPC Kifungu cha 35.",
        createdAtMs: nowMs - 4 * 3_600_000,
        slaDeadlineMs: nowMs + 20 * 3_600_000,
        status: "PENDING_24H",
        reviewerId: null,
        reviewerRationale: null,
        reviewedAtIso: null,
      },
      {
        ticketId: "hitl-cr-402",
        dukaId: "duka-zim-014",
        dukaName: "Tropicana Corner Duka",
        linkedB2bOrderId: "b2b-restock-784",
        verified14dCogsCents: 14_000_000,
        requestedPrincipalCents: 7_500_000,
        recommendedCeilingCents: 6_300_000, // 45% cap
        capBps: 4_500,
        cashDisbursementCents: 0,
        predictedPdPct: 10.8,
        baseLogOdds: -1.85,
        predictedLogOdds: -2.11,
        shapFactors: [
          {
            feature: "log1p_cogs_kes",
            code: "COGS_VOLUME_HEALTHY",
            shapLogOdds: -0.44,
            reasonEn: "Strong 14-day verified POS COGS anchors closed-loop headroom.",
            reasonSw: "Thamani kubwa ya mauzo ya COGS ya siku 14 inaongeza ukomo wa stoo.",
          },
          {
            feature: "deni_recovery_rate_bps",
            code: "DENI_RECOVERY_STRONG",
            shapLogOdds: -0.25,
            reasonEn: "High Digital Deni collection discipline supports 9:00 PM Ratiba sweeps.",
            reasonSw: "Ukusanyaji bora wa Digital Deni unahakikisha urejeshaji wa Ratiba saa tatu usiku.",
          },
          {
            feature: "unreconciled_till_anomalies_14d",
            code: "SHRINKAGE_ANOMALY_FLAG",
            shapLogOdds: 0.43,
            reasonEn: "1 unreconciled till-to-shelf clip flagged by Pro Anchor edge daemon.",
            reasonSw: "Kuna tukio 1 la droo na rafu linalohitaji uhakiki kabla ya kuongeza ukomo.",
          },
        ],
        summaryEn:
          "Requested principal exceeds 45% 14-day COGS ceiling; capped recommendation queued for 24-hour review.",
        summarySw:
          "Kiasi kilichoombwa kimezidi ukomo wa 45% ya COGS; pendekezo la ukomo liko kwenye uhakiki wa saa 24.",
        createdAtMs: nowMs - 2 * 3_600_000,
        slaDeadlineMs: nowMs + 22 * 3_600_000,
        status: "PENDING_24H",
        reviewerId: null,
        reviewerRationale: null,
        reviewedAtIso: null,
      },
    ],
    disputes: [
      {
        disputeId: "disp-501",
        orderId: "b2c-8942",
        dukaName: "Tropicana Corner Duka",
        consumerPlusCode: "6GCRQWH9+5M",
        escrowLockedCents: 48_500, // KES 485.00
        reasonCode: "DAMAGED_PACKAGING_30MIN_WINDOW",
        doorstepOtpVerified: true,
        deliveryPhotoSha256Short: "8a9f4c12d0b3...7e21",
        hasProAnchorEdgeClip: true,
        edgeClipManifestHashShort: "4f21b9e07c33...a910",
        edgeClipRetentionDays: 14,
        edgeClipBiometricDisabled: true,
        openedWithin30MinWindow: true,
        state: "OPEN",
        resolutionNote: null,
        resolvedBy: null,
      },
    ],
    auditLog: [],
  };
}
