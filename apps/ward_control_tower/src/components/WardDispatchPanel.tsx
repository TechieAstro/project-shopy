"use client";

import React, { useState } from "react";
import { ANTI_SUBSIDY_THRESHOLD_CENTS, formatKesCents } from "@shopy/ui-kit";
import {
  EV_MAX_PAYLOAD_KG,
  EV_MAX_VOLUME_LITERS,
  EV_MIN_RETURN_SOC_PCT,
  getRiderBatterySeverity,
  isWaveEligibleForDispatch,
} from "@/lib/controlTowerStore";
import type { ControlTowerState, EvRiderTelemetry, WardDukaNode } from "@/lib/types";

interface WardDispatchPanelProps {
  state: ControlTowerState;
  nowMs: number;
  onManualWaveDispatch: (params: {
    batchId: string;
    riderId: string;
    operatorId: string;
    overrideReason: string;
  }) => void;
  actionError: string | null;
}

export function WardDispatchPanel({
  state,
  nowMs,
  onManualWaveDispatch,
  actionError,
}: WardDispatchPanelProps) {
  const [selectedDuka, setSelectedDuka] = useState<WardDukaNode | null>(state.dukas[0] ?? null);
  const [overrideRiderByBatch, setOverrideRiderByBatch] = useState<Record<string, string>>({
    "wave-zim-101": state.riders[0]?.riderId ?? "",
    "wave-zim-102": state.riders[1]?.riderId ?? "",
  });
  const [overrideReasonByBatch, setOverrideReasonByBatch] = useState<Record<string, string>>({
    "wave-zim-101": "Cleared peak loop manual dispatch",
    "wave-zim-102": "Attempted override",
  });

  return (
    <div className="space-y-4">
      {actionError && (
        <div
          role="alert"
          data-testid="dispatch-constraint-alert"
          className="rounded border border-[#B91C1C] bg-[#FEF2F2] px-4 py-3 text-sm font-semibold text-[#B91C1C]"
        >
          {actionError}
        </div>
      )}

      <div className="grid grid-cols-1 gap-4 lg:grid-cols-12">
        {/* Left 6 cols: Zimmerman 1.9 km^2 Interactive Spatial Ward Grid */}
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4 lg:col-span-6">
          <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
            <div>
              <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
                Zimmerman Ward Spatial Sector Grid (1.9 km²)
              </h2>
              <p className="text-xs text-[#475569]">
                Mapped Dukas (Google Plus Codes), Spiro/Roam Swap Stations & Live EV Riders
              </p>
            </div>
            <span className="rounded border border-[#CBD5E1] bg-[#F8FAFC] px-2 py-0.5 text-[11px] font-semibold text-[#0F172A]">
              CRS: EPSG:4326 / UTM 37S
            </span>
          </div>

          <div className="relative overflow-hidden rounded border border-[#CBD5E1] bg-[#F8FAFC]">
            <svg
              viewBox="0 0 100 100"
              className="h-72 w-full"
              role="img"
              aria-label="Zimmerman Ward Dispatch Spatial Grid"
            >
              {/* Static engineering grid lines */}
              {[20, 40, 60, 80].map((pos) => (
                <g key={pos}>
                  <line x1={pos} y1={0} x2={pos} y2={100} stroke="#CBD5E1" strokeWidth="0.35" />
                  <line x1={0} y1={pos} x2={100} y2={pos} stroke="#CBD5E1" strokeWidth="0.35" />
                </g>
              ))}

              {/* Mtaa Wave 1.5 km geofence perimeter */}
              <circle
                cx={44}
                cy={46}
                r={26}
                fill="none"
                stroke="#1E3A8A"
                strokeWidth="0.6"
                strokeDasharray="2 1.5"
              />

              {/* Swap Stations */}
              {state.swapStations.map((st) => (
                <g key={st.stationId}>
                  <rect
                    x={st.gridX - 2.4}
                    y={st.gridY - 2.4}
                    width={4.8}
                    height={4.8}
                    fill="#0F172A"
                    rx={0.5}
                  />
                  <text x={st.gridX + 3.2} y={st.gridY + 1} fontSize="2.7" fill="#0F172A" fontWeight="600">
                    {st.oemSupported === "SPIRO_SWAP" ? "SPIRO SWAP" : "ROAM HUB"}
                  </text>
                </g>
              ))}

              {/* Duka Nodes */}
              {state.dukas.map((d) => (
                <g
                  key={d.dukaId}
                  onClick={() => setSelectedDuka(d)}
                  style={{ cursor: "pointer" }}
                >
                  <circle
                    cx={d.gridX}
                    cy={d.gridY}
                    r={selectedDuka?.dukaId === d.dukaId ? 3.2 : 2.5}
                    fill="#1E3A8A"
                    stroke="#FFFFFF"
                    strokeWidth="0.7"
                  />
                  <text x={d.gridX + 3.4} y={d.gridY + 0.8} fontSize="2.8" fill="#0F172A">
                    {d.plusCode}
                  </text>
                </g>
              ))}

              {/* Live EV Riders (static triangles, zero pulse) */}
              {state.riders.map((r) => {
                const sev = getRiderBatterySeverity(r.batterySocPct);
                const fillColor =
                  sev === "BREACH" ? "#B91C1C" : sev === "WARNING" ? "#B45309" : "#047857";
                return (
                  <g key={r.riderId}>
                    <polygon
                      points={`${r.gridX},${r.gridY - 2.8} ${r.gridX - 2.3},${r.gridY + 1.8} ${r.gridX + 2.3},${r.gridY + 1.8}`}
                      fill={fillColor}
                    />
                    <text x={r.gridX + 3} y={r.gridY + 2} fontSize="2.6" fill={fillColor} fontWeight="700">
                      {r.riderName.split(" ")[0]} ({r.batterySocPct}%)
                    </text>
                  </g>
                );
              })}
            </svg>
          </div>

          {/* Selected Duka SLA Inspector */}
          {selectedDuka && (
            <div className="mt-3 flex flex-wrap items-center justify-between gap-2 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-3 py-2 text-xs">
              <div>
                <span className="font-bold text-[#0F172A]">{selectedDuka.name}</span>{" "}
                <span className="font-mono text-[#475569]">({selectedDuka.plusCode})</span>
                <p className="text-[#475569]">
                  {selectedDuka.zoneLabel} •{" "}
                  {selectedDuka.isProAnchor ? "SHOPY Pro Anchor" : "SHOPY Lite"}
                </p>
              </div>
              <div className="flex items-center gap-3">
                <span className="shopy-tabular rounded bg-[#ECFDF5] px-2 py-1 font-semibold tabular-nums text-[#047857]">
                  Fulfillment SLA: {selectedDuka.slaScorePct.toFixed(1)}%
                </span>
                <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                  Queue: {selectedDuka.activeQueueOrders}
                </span>
              </div>
            </div>
          )}
        </section>

        {/* Right 6 cols: Live EV Fleet Telemetry (Spiro & Roam Air, >= 18% Return Reserve) */}
        <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4 lg:col-span-6">
          <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
            <div>
              <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
                EV Fleet Telemetry & Battery Reserve Monitor
              </h2>
              <p className="text-xs text-[#475569]">
                Return Reserve Floor: {EV_MIN_RETURN_SOC_PCT}% SoC • Max Payload {EV_MAX_PAYLOAD_KG} kg /{" "}
                {EV_MAX_VOLUME_LITERS} L
              </p>
            </div>
          </div>

          <div className="space-y-3">
            {state.riders.map((rider: EvRiderTelemetry) => {
              const sev = getRiderBatterySeverity(rider.batterySocPct);
              const payloadPct = Math.min(100, Math.round((rider.payloadKg / EV_MAX_PAYLOAD_KG) * 100));
              const volPct = Math.min(100, Math.round((rider.volumeLiters / EV_MAX_VOLUME_LITERS) * 100));

              return (
                <div
                  key={rider.riderId}
                  data-testid={`rider-card-${rider.riderId}`}
                  className={
                    sev === "BREACH"
                      ? "rounded border border-[#B91C1C] bg-[#FEF2F2] p-3"
                      : "rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3"
                  }
                >
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="flex items-center gap-2">
                      <span className="text-sm font-semibold text-[#0F172A]">{rider.riderName}</span>
                      <span className="rounded border border-[#CBD5E1] bg-[#FFFFFF] px-1.5 py-0.5 font-mono text-[11px] font-semibold text-[#0F172A]">
                        {rider.oemType === "SPIRO_SWAP" ? "Spiro Swap" : "Roam Air Dual"}
                      </span>
                    </div>

                    {sev === "BREACH" ? (
                      <span
                        data-testid={`soc-alert-${rider.riderId}`}
                        className="shopy-tabular rounded bg-[#B91C1C] px-2 py-0.5 text-xs font-bold tabular-nums text-[#FFFFFF]"
                      >
                        BELOW 18% RETURN RESERVE ({rider.batterySocPct}% SoC)
                      </span>
                    ) : sev === "WARNING" ? (
                      <span
                        data-testid={`soc-warning-${rider.riderId}`}
                        className="shopy-tabular rounded bg-[#FFFBEB] px-2 py-0.5 text-xs font-semibold tabular-nums text-[#92400E]"
                      >
                        LOW RESERVE WATCH ({rider.batterySocPct}% SoC)
                      </span>
                    ) : (
                      <span className="shopy-tabular rounded bg-[#ECFDF5] px-2 py-0.5 text-xs font-semibold tabular-nums text-[#047857]">
                        RESERVE OK ({rider.batterySocPct}% SoC)
                      </span>
                    )}
                  </div>

                  <div className="mt-2 grid grid-cols-2 gap-3 text-xs">
                    <div>
                      <div className="mb-1 flex justify-between text-[#475569]">
                        <span>Payload</span>
                        <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                          {rider.payloadKg} / {EV_MAX_PAYLOAD_KG} kg
                        </span>
                      </div>
                      <div className="h-2 w-full overflow-hidden rounded bg-[#CBD5E1]">
                        <div
                          className="h-full bg-[#1E3A8A]"
                          style={{ width: `${payloadPct}%` }}
                        />
                      </div>
                    </div>
                    <div>
                      <div className="mb-1 flex justify-between text-[#475569]">
                        <span>Volume</span>
                        <span className="shopy-tabular font-semibold tabular-nums text-[#0F172A]">
                          {rider.volumeLiters} / {EV_MAX_VOLUME_LITERS} L
                        </span>
                      </div>
                      <div className="h-2 w-full overflow-hidden rounded bg-[#CBD5E1]">
                        <div
                          className="h-full bg-[#047857]"
                          style={{ width: `${volPct}%` }}
                        />
                      </div>
                    </div>
                  </div>
                </div>
              );
            })}
          </div>
        </section>
      </div>

      {/* Active Mtaa Wave 30-Min Compound Batches & Anti-Subsidy Enforcement */}
      <section className="rounded border border-[#CBD5E1] bg-[#FFFFFF] p-4">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2 border-b border-[#CBD5E1] pb-2">
          <div>
            <h2 className="text-sm font-semibold uppercase tracking-wide text-[#0F172A]">
              Active Mtaa Wave 30-Minute Batches (Hard Anti-Subsidy Gate)
            </h2>
            <p className="text-xs text-[#475569]">
              Baskets below {formatKesCents(ANTI_SUBSIDY_THRESHOLD_CENTS)} have solo express dispatch
              blocked and require &ge; 3 pooled drops inside 1–2 km loop geofence.
            </p>
          </div>
        </div>

        <div className="space-y-3">
          {state.waves.map((wave) => {
            const elig = isWaveEligibleForDispatch(wave);
            const minsLeft = Math.max(0, Math.round((wave.windowEndsAtMs - nowMs) / 60_000));
            const selectedRider = overrideRiderByBatch[wave.batchId] ?? state.riders[0]?.riderId ?? "";
            const reasonText = overrideReasonByBatch[wave.batchId] ?? "";

            return (
              <div
                key={wave.batchId}
                data-testid={`wave-card-${wave.batchId}`}
                className="rounded border border-[#CBD5E1] bg-[#F8FAFC] p-3"
              >
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div className="flex flex-wrap items-center gap-2">
                    <span className="font-mono text-sm font-bold text-[#0F172A]">
                      {wave.batchId}
                    </span>
                    <span className="text-sm font-semibold text-[#0F172A]">{wave.zoneName}</span>
                    <span className="shopy-tabular rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2 py-0.5 text-xs tabular-nums text-[#475569]">
                      {wave.orders.length} drops • {(wave.geofenceRadiusMeters / 1000).toFixed(2)} km •{" "}
                      {minsLeft}m window
                    </span>
                  </div>

                  {!elig.eligible ? (
                    <span
                      data-testid={`wave-status-${wave.batchId}`}
                      className="rounded bg-[#FEF2F2] px-2.5 py-1 text-xs font-bold text-[#B91C1C]"
                    >
                      SOLO DISPATCH BLOCKED (&lt; 3 DROPS FOR SUB-KES 250)
                    </span>
                  ) : wave.status === "DISPATCHED" ? (
                    <span
                      data-testid={`wave-status-${wave.batchId}`}
                      className="rounded bg-[#ECFDF5] px-2.5 py-1 text-xs font-bold text-[#047857]"
                    >
                      DISPATCHED
                    </span>
                  ) : (
                    <span
                      data-testid={`wave-status-${wave.batchId}`}
                      className="rounded bg-[#ECFDF5] px-2.5 py-1 text-xs font-semibold text-[#047857]"
                    >
                      MTAA WAVE READY ({wave.orders.length} DROPS)
                    </span>
                  )}
                </div>

                {/* Orders inside wave showing sub-KES 250 hard gate tags */}
                <div className="mt-2 grid grid-cols-1 gap-2 sm:grid-cols-3">
                  {wave.orders.map((ord) => (
                    <div
                      key={ord.orderId}
                      className="flex items-center justify-between rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2.5 py-1.5 text-xs"
                    >
                      <div>
                        <span className="font-mono font-semibold text-[#0F172A]">{ord.orderId}</span>
                        <span className="ml-1.5 text-[#475569]">{ord.consumerPlusCode}</span>
                      </div>
                      <div className="flex items-center gap-1.5">
                        <span className="shopy-tabular font-bold tabular-nums text-[#0F172A]">
                          {formatKesCents(ord.basketCents)}
                        </span>
                        {ord.basketCents < ANTI_SUBSIDY_THRESHOLD_CENTS && (
                          <span className="rounded bg-[#FFFBEB] px-1.5 py-0.5 text-[10px] font-bold text-[#92400E]">
                            SOLO BLOCKED
                          </span>
                        )}
                      </div>
                    </div>
                  ))}
                </div>

                {/* Manual Wave Override Controls */}
                <div className="mt-3 flex flex-wrap items-center gap-2 border-t border-[#CBD5E1] pt-2.5">
                  <select
                    aria-label={`Select EV Rider for ${wave.batchId}`}
                    value={selectedRider}
                    onChange={(e) =>
                      setOverrideRiderByBatch((prev) => ({
                        ...prev,
                        [wave.batchId]: e.target.value,
                      }))
                    }
                    className="min-h-[40px] rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2 text-xs text-[#0F172A]"
                  >
                    {state.riders.map((r) => (
                      <option key={r.riderId} value={r.riderId}>
                        {r.riderName} ({r.batterySocPct}% SoC)
                      </option>
                    ))}
                  </select>
                  <input
                    type="text"
                    aria-label={`Override rationale for ${wave.batchId}`}
                    value={reasonText}
                    onChange={(e) =>
                      setOverrideReasonByBatch((prev) => ({
                        ...prev,
                        [wave.batchId]: e.target.value,
                      }))
                    }
                    placeholder="Manual override rationale"
                    className="min-h-[40px] flex-1 rounded border border-[#CBD5E1] bg-[#FFFFFF] px-2.5 text-xs text-[#0F172A]"
                  />
                  <button
                    type="button"
                    data-testid={`dispatch-wave-${wave.batchId}`}
                    onClick={() =>
                      onManualWaveDispatch({
                        batchId: wave.batchId,
                        riderId: selectedRider,
                        operatorId: "ward-ops-nairobi-01",
                        overrideReason: reasonText,
                      })
                    }
                    className="min-h-[40px] rounded bg-[#1E3A8A] px-3 text-xs font-semibold text-[#FFFFFF] hover:bg-[#1D4ED8]"
                  >
                    Manual Wave Dispatch
                  </button>
                </div>
              </div>
            );
          })}
        </div>
      </section>
    </div>
  );
}
