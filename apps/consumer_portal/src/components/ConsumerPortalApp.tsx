"use client";

import React, { useState } from "react";
import {
  AntiSubsidyCheckoutError,
  EscrowDisputeError,
  confirmDoorstepOtpDelivery,
  createEscrowOrder,
  submit30MinPhotoRefundClaim,
  validatePlusCodeAndLandmark,
} from "@/lib/consumerStore";
import { INITIAL_CATALOG_LISTINGS, INITIAL_CONSUMER_ADDRESS } from "@/lib/seedData";
import type {
  CatalogProductListing,
  ConsumerAddress,
  ConsumerBasketItem,
  ConsumerEscrowOrder,
  DeliveryMode,
  DukaOffer,
  Locale,
} from "@/lib/types";
import { ChannelsCompanionView } from "./ChannelsCompanionView";
import { CheckoutEscrowView } from "./CheckoutEscrowView";
import { StorefrontDiscoveryView } from "./StorefrontDiscoveryView";

type PortalTab = "discover" | "checkout" | "channels";

export function ConsumerPortalApp() {
  const [locale, setLocale] = useState<Locale>("en");
  const [activeTab, setActiveTab] = useState<PortalTab>("discover");
  const [address, setAddress] = useState<ConsumerAddress>(INITIAL_CONSUMER_ADDRESS);
  const [addressError, setAddressError] = useState<string | null>(null);
  const [basket, setBasket] = useState<ConsumerBasketItem[]>([]);
  const [orders, setOrders] = useState<ConsumerEscrowOrder[]>([]);
  const [checkoutError, setCheckoutError] = useState<string | null>(null);

  const sw = locale === "sw";
  const basketCount = basket.reduce((acc, i) => acc + i.quantity, 0);

  const handleSaveAddress = (nextAddr: ConsumerAddress) => {
    try {
      setAddress(validatePlusCodeAndLandmark(nextAddr));
      setAddressError(null);
    } catch (err) {
      setAddressError(err instanceof Error ? err.message : "Invalid delivery profile");
    }
  };

  const handleAddOffer = (product: CatalogProductListing, offer: DukaOffer) => {
    setBasket((prev) => {
      const idx = prev.findIndex(
        (i) => i.skuId === product.skuId && i.dukaId === offer.dukaId
      );
      if (idx >= 0) {
        return prev.map((item, k) =>
          k === idx ? { ...item, quantity: item.quantity + 1 } : item
        );
      }
      return [
        ...prev,
        {
          skuId: product.skuId,
          productName: sw ? product.nameSw : product.name,
          dukaId: offer.dukaId,
          dukaName: offer.dukaName,
          unitPriceCents: offer.priceCents,
          quantity: 1,
        },
      ];
    });
  };

  const handlePlaceOrder = (requestedMode: DeliveryMode) => {
    try {
      const order = createEscrowOrder({
        orderSeq: orders.length + 1,
        items: basket,
        address,
        requestedMode,
      });
      setOrders((prev) => [order, ...prev]);
      setBasket([]);
      setCheckoutError(null);
    } catch (err) {
      setCheckoutError(
        err instanceof AntiSubsidyCheckoutError || err instanceof Error
          ? err.message
          : "Checkout failed"
      );
    }
  };

  return (
    <div className="min-h-screen bg-[#F8FAFC] text-[#0F172A]">
      <header className="border-b border-[#1E293B] bg-[#0F172A] text-[#FFFFFF]">
        <div className="mx-auto flex max-w-6xl flex-wrap items-center justify-between gap-3 px-4 py-3">
          <div>
            <div className="flex items-center gap-2">
              <h1 className="text-base font-bold tracking-tight">
                {sw ? "SHOPY Soko la Mtaa" : "SHOPY Neighborhood Storefront"}
              </h1>
              <span className="rounded bg-[#1E3A8A] px-2 py-0.5 font-mono text-[11px] font-semibold">
                {address.plusCode} • {address.landmark}
              </span>
            </div>
            <p className="text-xs text-[#CBD5E1]">
              {sw
                ? "Linganisha bei za maduka karibu nawe • Uhalali wa 2D • Mtaa Wave EV"
                : "Verified Multi-Duka Prices • Factory 2D Provenance • Mtaa Wave Escrow"}
            </p>
          </div>

          <button
            type="button"
            data-testid="consumer-locale-toggle"
            onClick={() => setLocale((l) => (l === "en" ? "sw" : "en"))}
            className="min-h-[40px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
          >
            {sw ? "English" : "Kiswahili"}
          </button>
        </div>

        <nav className="mx-auto flex max-w-6xl gap-1 overflow-x-auto px-4 pb-2">
          <button
            type="button"
            data-testid="consumer-tab-discover"
            onClick={() => setActiveTab("discover")}
            className={
              activeTab === "discover"
                ? "min-h-[42px] rounded bg-[#1E3A8A] px-4 text-xs font-semibold text-[#FFFFFF]"
                : "min-h-[42px] rounded px-4 text-xs font-medium text-[#CBD5E1] hover:bg-[#1E293B]"
            }
          >
            {sw ? "Linganisha Bei & Uhalali" : "Compare Duka Prices"}
          </button>
          <button
            type="button"
            data-testid="consumer-tab-checkout"
            onClick={() => setActiveTab("checkout")}
            className={
              activeTab === "checkout"
                ? "min-h-[42px] rounded bg-[#1E3A8A] px-4 text-xs font-semibold text-[#FFFFFF]"
                : "min-h-[42px] rounded px-4 text-xs font-medium text-[#CBD5E1] hover:bg-[#1E293B]"
            }
          >
            {sw ? `Kikapu & Escrow (${basketCount})` : `Cart & Escrow (${basketCount})`}
          </button>
          <button
            type="button"
            data-testid="consumer-tab-channels"
            onClick={() => setActiveTab("channels")}
            className={
              activeTab === "channels"
                ? "min-h-[42px] rounded bg-[#1E3A8A] px-4 text-xs font-semibold text-[#FFFFFF]"
                : "min-h-[42px] rounded px-4 text-xs font-medium text-[#CBD5E1] hover:bg-[#1E293B]"
            }
          >
            {sw ? "USSD (*384*746#) & WhatsApp" : "USSD (*384*746#) & WhatsApp"}
          </button>
        </nav>
      </header>

      <main className="mx-auto max-w-6xl px-4 py-4">
        {activeTab === "discover" && (
          <StorefrontDiscoveryView
            locale={locale}
            address={address}
            listings={INITIAL_CATALOG_LISTINGS}
            addressError={addressError}
            onSaveAddress={handleSaveAddress}
            onAddOfferToBasket={handleAddOffer}
          />
        )}

        {activeTab === "checkout" && (
          <CheckoutEscrowView
            locale={locale}
            address={address}
            basket={basket}
            orders={orders}
            checkoutError={checkoutError}
            onAdjustItemQty={(skuId, dukaId, delta) => {
              setBasket((prev) =>
                prev
                  .map((i) =>
                    i.skuId === skuId && i.dukaId === dukaId
                      ? { ...i, quantity: i.quantity + delta }
                      : i
                  )
                  .filter((i) => i.quantity > 0)
              );
            }}
            onPlaceEscrowOrder={handlePlaceOrder}
            onVerifyOtpDelivery={(orderId, otp) => {
              try {
                setOrders((prev) =>
                  prev.map((o) => (o.orderId === orderId ? confirmDoorstepOtpDelivery(o, otp) : o))
                );
                setCheckoutError(null);
              } catch (err) {
                setCheckoutError(
                  err instanceof EscrowDisputeError || err instanceof Error
                    ? err.message
                    : "OTP verification failed"
                );
              }
            }}
            onSubmitRefundClaim={(params) => {
              try {
                setOrders((prev) =>
                  prev.map((o) =>
                    o.orderId === params.orderId
                      ? submit30MinPhotoRefundClaim(o, {
                          reason: params.reason,
                          photoFilename: params.photoFilename,
                          photoSha256: params.photoSha256,
                          nowMs: Date.now(),
                        })
                      : o
                  )
                );
                setCheckoutError(null);
              } catch (err) {
                setCheckoutError(
                  err instanceof EscrowDisputeError || err instanceof Error
                    ? err.message
                    : "Refund submission failed"
                );
              }
            }}
          />
        )}

        {activeTab === "channels" && (
          <ChannelsCompanionView
            locale={locale}
            address={address}
            activeOtp={orders[0]?.doorstepOtp ?? null}
            onToggleLocale={setLocale}
            onTriggerQuickReorder={(items) => {
              const order = createEscrowOrder({
                orderSeq: orders.length + 1,
                items,
                address,
                requestedMode: "MTAA_WAVE_30M",
              });
              setOrders((prev) => [order, ...prev]);
            }}
          />
        )}
      </main>
    </div>
  );
}
