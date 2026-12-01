import { ANTI_SUBSIDY_THRESHOLD_CENTS, formatKesCents } from "@shopy/ui-kit";
import type { ConsumerAddress, ConsumerBasketItem, Locale } from "./types";

export interface UssdStepResponse {
  prefix: "CON" | "END";
  screenText: string;
  triggeredReorder?: {
    items: ConsumerBasketItem[];
    deliveryMode: "MTAA_WAVE_30M" | "EXPRESS_EV";
  };
  newLocale?: Locale;
}

export const USSD_LAST_BASKET_PRESET: ConsumerBasketItem = {
  skuId: "sku-sugar-kadogo-50",
  productName: "Kabras Sugar Kadogo (500g Scoop)",
  dukaId: "duka-zim-001",
  dukaName: "Kwa Mama Njeri Enterprises",
  unitPriceCents: 4_800, // KES 48.00 (x2 = KES 96.00 < KES 250 -> Mtaa Wave)
  quantity: 2,
};

export function evaluateUssdSessionInput(params: {
  textChain: string;
  address: ConsumerAddress;
  locale: Locale;
  activeOtp: string | null;
  deniBalanceCents: number;
}): UssdStepResponse {
  const parts = params.textChain === "" ? [] : params.textChain.split("*");
  const sw = params.locale === "sw";

  if (parts.length === 0) {
    return {
      prefix: "CON",
      screenText: sw
        ? `Karibu SHOPY (*384*746#) • ${params.address.plusCode} (${params.address.landmark})\n1. Agiza Tena Haraka (KES 96.00)\n2. Angalia Deni Langu\n3. Pata Namba ya Siri (OTP)\n4. Badili kwenda English`
        : `Welcome to SHOPY (*384*746#) • ${params.address.plusCode} (${params.address.landmark})\n1. Quick Reorder Last Basket (KES 96.00)\n2. Check Digital Deni Balance\n3. View Doorstep 4-Digit OTP\n4. Switch to Kiswahili`,
    };
  }

  const root = parts[0];
  if (root === "1") {
    const subtotal = USSD_LAST_BASKET_PRESET.unitPriceCents * USSD_LAST_BASKET_PRESET.quantity;
    const isWave = subtotal < ANTI_SUBSIDY_THRESHOLD_CENTS;
    if (parts.length === 1) {
      return {
        prefix: "CON",
        screenText: sw
          ? `Agizo: 2x ${USSD_LAST_BASKET_PRESET.productName} = ${formatKesCents(subtotal)}\nNjia: ${isWave ? "Mtaa Wave (KES 15.00)" : "Express EV"}\nAnwani: ${params.address.plusCode}\n1. Thibitisha M-PESA STK Push\n0. Ghairi`
          : `Basket: 2x ${USSD_LAST_BASKET_PRESET.productName} = ${formatKesCents(subtotal)}\nDispatch: ${isWave ? "Mtaa Wave 30m (KES 15.00)" : "Express EV"}\nDrop: ${params.address.plusCode}\n1. Confirm M-PESA STK Push\n0. Cancel`,
      };
    }
    if (parts[1] === "1") {
      return {
        prefix: "END",
        triggeredReorder: {
          items: [USSD_LAST_BASKET_PRESET],
          deliveryMode: isWave ? "MTAA_WAVE_30M" : "EXPRESS_EV",
        },
        screenText: sw
          ? `M-PESA STK Push imetumwa kwa ${params.address.msisdn} (${formatKesCents(subtotal + 1_500)}) kwenda ${params.address.plusCode}.`
          : `M-PESA STK Push sent to ${params.address.msisdn} (${formatKesCents(subtotal + 1_500)}) for ${params.address.plusCode}.`,
      };
    }
    return {
      prefix: "END",
      screenText: sw ? "Agizo limeghairiwa." : "Reorder cancelled.",
    };
  }

  if (root === "2") {
    return {
      prefix: "END",
      screenText: sw
        ? `Deni lako la sasa: ${formatKesCents(params.deniBalanceCents)}`
        : `Your current Digital Deni tab balance: ${formatKesCents(params.deniBalanceCents)}`,
    };
  }

  if (root === "3") {
    return {
      prefix: "END",
      screenText: params.activeOtp
        ? sw
          ? `Namba yako ya Siri ya Mlangoni (OTP): ${params.activeOtp}`
          : `Your active doorstep 4-digit OTP: ${params.activeOtp}`
        : sw
          ? "Hakuna agizo linalosubiri OTP kwa sasa."
          : "No active escrow order awaiting OTP.",
    };
  }

  if (root === "4") {
    const toggled: Locale = params.locale === "en" ? "sw" : "en";
    return {
      prefix: "END",
      newLocale: toggled,
      screenText: toggled === "sw" ? "Lugha imebadilishwa kuwa Kiswahili." : "Language switched to English.",
    };
  }

  return {
    prefix: "END",
    screenText: sw ? "Chaguo batili. Piga *384*746# tena." : "Invalid option. Redial *384*746#.",
  };
}
