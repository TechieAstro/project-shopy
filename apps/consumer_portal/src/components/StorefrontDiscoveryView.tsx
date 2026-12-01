"use client";

import React, { useState } from "react";
import { NON_BINDING_RRP_LABEL, formatKesCents } from "@shopy/ui-kit";
import { KENYAN_LANDMARK_PRESETS } from "@/lib/seedData";
import type {
  CatalogProductListing,
  ConsumerAddress,
  DukaOffer,
  Locale,
} from "@/lib/types";

interface StorefrontDiscoveryViewProps {
  locale: Locale;
  address: ConsumerAddress;
  listings: CatalogProductListing[];
  onSaveAddress: (nextAddr: ConsumerAddress) => void;
  onAddOfferToBasket: (product: CatalogProductListing, offer: DukaOffer) => void;
  addressError: string | null;
}

export function StorefrontDiscoveryView({
  locale,
  address,
  listings,
  onSaveAddress,
  onAddOfferToBasket,
  addressError,
}: StorefrontDiscoveryViewProps) {
  const sw = locale === "sw";
  const [plusCodeDraft, setPlusCodeDraft] = useState(address.plusCode);
  const [landmarkDraft, setLandmarkDraft] = useState(address.landmark);
  const [msisdnDraft, setMsisdnDraft] = useState(address.msisdn);
  const [savedBanner, setSavedBanner] = useState(false);

  const handleSave = (e: React.FormEvent) => {
    e.preventDefault();
    onSaveAddress({
      ...address,
      plusCode: plusCodeDraft,
      landmark: landmarkDraft,
      msisdn: msisdnDraft,
    });
    setSavedBanner(true);
  };

  return (
    <div className="space-y-4">
      {/* Saved Google Plus Code + Landmark Panel */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              {sw
                ? "Anwani Yako ya Google Plus Code & Alama ya Mtaa"
                : "Saved Google Plus Code & Delivery Landmark"}
            </h2>
            <p className="text-xs text-[#475569]">
              {sw
                ? "Maduka ya karibu ndani ya mita 2,000 pekee yanaonyeshwa."
                : "Showing verified Zimmerman dukas within your <= 2.0 km EV geofence."}
            </p>
          </div>
          {savedBanner && !addressError && (
            <span className="rounded bg-[#ECFDF5] px-2 py-0.5 text-xs font-semibold text-[#047857]">
              {sw ? "Anwani Imehifadhiwa" : "Location Saved"}
            </span>
          )}
        </div>

        {addressError && (
          <div
            role="alert"
            className="mb-3 rounded border border-[#B91C1C] bg-[#FEF2F2] px-3 py-2 text-xs font-semibold text-[#B91C1C]"
          >
            {addressError}
          </div>
        )}

        <form onSubmit={handleSave} className="grid grid-cols-1 gap-3 sm:grid-cols-4">
          <label className="text-xs font-medium text-[#475569]">
            Google Plus Code
            <input
              type="text"
              aria-label="Google Plus Code"
              value={plusCodeDraft}
              onChange={(e) => {
                setSavedBanner(false);
                setPlusCodeDraft(e.target.value);
              }}
              className="mt-1 min-h-[42px] w-full rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 font-mono text-xs text-[#0F172A]"
            />
          </label>
          <label className="text-xs font-medium text-[#475569]">
            {sw ? "Alama ya Mtaa (Landmark)" : "Estate Landmark"}
            <select
              aria-label="Estate Landmark"
              value={landmarkDraft}
              onChange={(e) => {
                setSavedBanner(false);
                setLandmarkDraft(e.target.value);
              }}
              className="mt-1 min-h-[42px] w-full rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 text-xs text-[#0F172A]"
            >
              {KENYAN_LANDMARK_PRESETS.map((lm) => (
                <option key={lm} value={lm}>
                  {lm}
                </option>
              ))}
            </select>
          </label>
          <label className="text-xs font-medium text-[#475569]">
            M-PESA MSISDN
            <input
              type="tel"
              aria-label="M-PESA MSISDN"
              value={msisdnDraft}
              onChange={(e) => {
                setSavedBanner(false);
                setMsisdnDraft(e.target.value);
              }}
              className="mt-1 min-h-[42px] w-full rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2.5 font-mono text-xs text-[#0F172A]"
            />
          </label>
          <div className="flex items-end">
            <button
              type="submit"
              data-testid="save-address-btn"
              className="min-h-[42px] w-full rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
            >
              {sw ? "Hifadhi Anwani" : "Save Delivery Plus Code"}
            </button>
          </div>
        </form>
      </section>

      {/* Multi-Duka Price Comparison & 2D Batch Provenance Cards */}
      <div className="space-y-4">
        {listings.map((product) => {
          const sortedOffers = [...product.offers].sort((a, b) => a.priceCents - b.priceCents);
          const bestPrice = sortedOffers[0]?.priceCents ?? product.nonBindingRrpCents;
          const savingsVsRrpCents = Math.max(0, product.nonBindingRrpCents - bestPrice);

          return (
            <section
              key={product.skuId}
              data-testid={`product-compare-${product.skuId}`}
              className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4"
            >
              <div className="flex flex-wrap items-start justify-between gap-2 border-b border-[#CBD5E1] pb-3">
                <div>
                  <div className="flex flex-wrap items-center gap-2">
                    <h3 className="text-sm font-bold text-[#0F172A]">
                      {sw ? product.nameSw : product.name}
                    </h3>
                    <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-1.5 py-0.5 font-mono text-[11px] text-[#475569]">
                      GTIN {product.gtin}
                    </span>
                    {product.acaProvenanceVerified && (
                      <span
                        data-testid={`provenance-badge-${product.skuId}`}
                        className="rounded bg-[#ECFDF5] px-2 py-0.5 text-[11px] font-semibold text-[#047857]"
                      >
                        {sw ? "Uhalali wa 2D Umethibitishwa" : "ACA 2D Batch Verified"} •{" "}
                        {product.batchCode}
                      </span>
                    )}
                  </div>
                  <p className="mt-1 text-xs text-[#475569]">
                    {product.kebsPermit} • {sw ? "Mwisho wa Matumizi" : "Expiry"}:{" "}
                    {product.expiryDate}
                  </p>
                </div>

                <div className="text-right">
                  <p className="text-[11px] font-medium text-[#475569]">
                    {sw ? NON_BINDING_RRP_LABEL.sw : NON_BINDING_RRP_LABEL.en}
                  </p>
                  <p className="shopy-tabular text-sm font-bold tabular-nums text-[#0F172A]">
                    {formatKesCents(product.nonBindingRrpCents)}
                  </p>
                  {savingsVsRrpCents > 0 && (
                    <span className="shopy-tabular text-[11px] font-semibold tabular-nums text-[#047857]">
                      {sw ? "Okoa hadi" : "Save up to"} {formatKesCents(savingsVsRrpCents)}
                    </span>
                  )}
                </div>
              </div>

              <div className="mt-3 grid grid-cols-1 gap-2 md:grid-cols-3">
                {sortedOffers.map((offer, idx) => (
                  <div
                    key={offer.dukaId}
                    data-testid={`offer-${product.skuId}-${offer.dukaId}`}
                    className={
                      idx === 0
                        ? "flex flex-col justify-between rounded border border-[#1E3A8A] bg-[#F8FAFC] p-3"
                        : "flex flex-col justify-between rounded border border-[#CBD5E1] bg-[#FFFFFF] p-3"
                    }
                  >
                    <div>
                      <div className="flex items-start justify-between gap-2">
                        <span className="text-xs font-bold text-[#0F172A]">{offer.dukaName}</span>
                        {idx === 0 && (
                          <span className="rounded bg-[#ECFDF5] px-1.5 py-0.5 text-[10px] font-bold text-[#047857]">
                            {sw ? "BEI NAFUU" : "LOWEST NEAR YOU"}
                          </span>
                        )}
                      </div>
                      <p className="shopy-tabular mt-1 text-[11px] tabular-nums text-[#475569]">
                        {offer.distanceMeters}m • {offer.dukaPlusCode} • SLA{" "}
                        {offer.fulfillmentSlaPct}%
                      </p>
                    </div>

                    <div className="mt-3 flex items-center justify-between gap-2">
                      <div>
                        <span className="shopy-tabular text-base font-bold tabular-nums text-[#0F172A]">
                          {formatKesCents(offer.priceCents)}
                        </span>
                        <p className="shopy-tabular text-[10px] tabular-nums text-[#475569]">
                          {offer.availableUnits} {sw ? "zimebaki" : "in stock"}
                        </p>
                      </div>
                      <button
                        type="button"
                        data-testid={`add-offer-${product.skuId}-${offer.dukaId}`}
                        onClick={() => onAddOfferToBasket(product, offer)}
                        className="min-h-[42px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
                      >
                        {sw ? "+ Weka Kikapuni" : "+ Add to Cart"}
                      </button>
                    </div>
                  </div>
                ))}
              </div>
            </section>
          );
        })}
      </div>
    </div>
  );
}
