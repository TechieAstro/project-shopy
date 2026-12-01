import fs from "node:fs";
import path from "node:path";
import React from "react";
import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, describe, expect, it } from "vitest";
import { validateUiCodeCompliance } from "@shopy/ui-kit";
import { WardControlTowerApp } from "@/components/WardControlTowerApp";
import {
  ControlTowerConstraintError,
  applyDisputeResolution,
  applyHitlCreditDecision,
  applyManualWaveDispatch,
  formatSlaCountdown,
  getRiderBatterySeverity,
  isWaveEligibleForDispatch,
} from "@/lib/controlTowerStore";
import { BASE_NOW_MS, createInitialControlTowerState } from "@/lib/seedData";

afterEach(() => {
  cleanup();
});

describe("Portal 2: Ward Command, EV Fleet & ODPC Sec 35 Compliance Workbench", () => {
  it("enforces sub-KES 250 Mtaa Wave batching gate and 18% SoC return reserve lock", () => {
    const state = createInitialControlTowerState(BASE_NOW_MS);

    // wave-zim-102 has sub-KES 250 orders and only 2 drops -> MUST be blocked
    const sub250UnderPooled = state.waves.find((w) => w.batchId === "wave-zim-102")!;
    expect(isWaveEligibleForDispatch(sub250UnderPooled).eligible).toBe(false);
    expect(() =>
      applyManualWaveDispatch(state, {
        batchId: "wave-zim-102",
        riderId: "ev-rider-01",
        operatorId: "ops-1",
        overrideReason: "Emergency override attempt",
      })
    ).toThrow(ControlTowerConstraintError);

    // wave-zim-101 has >= 3 drops -> eligible, but rider-02 (16% Roam Air) MUST be blocked (< 18% reserve)
    expect(getRiderBatterySeverity(16)).toBe("BREACH");
    expect(getRiderBatterySeverity(21)).toBe("WARNING");
    expect(getRiderBatterySeverity(64)).toBe("HEALTHY");
    expect(() =>
      applyManualWaveDispatch(state, {
        batchId: "wave-zim-101",
        riderId: "ev-rider-02",
        operatorId: "ops-1",
        overrideReason: "Assign low battery rider",
      })
    ).toThrow(/18% minimum return-to-swap reserve/);

    // Assigning healthy rider-01 (64% SoC) succeeds and writes audit log
    const updated = applyManualWaveDispatch(state, {
      batchId: "wave-zim-101",
      riderId: "ev-rider-01",
      operatorId: "ops-1",
      overrideReason: "Wave pooled and cleared",
    });
    expect(updated.waves.find((w) => w.batchId === "wave-zim-101")?.status).toBe("DISPATCHED");
    expect(updated.auditLog[0]?.actionType).toBe("WAVE_OVERRIDE");
  });

  it("requires written rationale for ODPC Section 35 HITL sign-off and dispute resolution", () => {
    const state = createInitialControlTowerState(BASE_NOW_MS);
    expect(formatSlaCountdown(BASE_NOW_MS + 3_720_000, BASE_NOW_MS)).toBe("1h 02m remaining");
    expect(formatSlaCountdown(BASE_NOW_MS - 1_000, BASE_NOW_MS)).toBe("OVERDUE (SLA BREACHED)");

    expect(() =>
      applyHitlCreditDecision(state, {
        ticketId: "hitl-cr-401",
        disposition: "APPROVED",
        reviewerId: "risk-01",
        rationale: "   ",
      })
    ).toThrow(ControlTowerConstraintError);

    const afterHitl = applyHitlCreditDecision(state, {
      ticketId: "hitl-cr-401",
      disposition: "OVERRIDDEN",
      reviewerId: "risk-officer-ke-004",
      rationale: "Verified bank M-PESA settlement statements for past 30 days.",
    });
    expect(afterHitl.hitlQueue.find((t) => t.ticketId === "hitl-cr-401")?.status).toBe("OVERRIDDEN");

    const afterDispute = applyDisputeResolution(afterHitl, {
      disputeId: "disp-501",
      newState: "REFUND_APPROVED",
      reviewerId: "risk-officer-ke-004",
      resolutionNote: "Confirmed crushed seal on Pro Anchor clip & doorstep photo.",
    });
    expect(afterDispute.disputes.find((d) => d.disputeId === "disp-501")?.state).toBe(
      "REFUND_APPROVED"
    );
    expect(afterDispute.auditLog).toHaveLength(2);
  });

  it("renders interactive ward dispatch, blocks invalid UI dispatch, and completes HITL & dispute flows", () => {
    render(<WardControlTowerApp />);

    // Verify EV reserve breach alert and sub-KES 250 gate badge render visibly
    expect(screen.getByTestId("kpi-reserve-breaches")).toHaveTextContent("1 Rider(s) Locked");
    expect(screen.getByTestId("soc-alert-ev-rider-02")).toHaveTextContent(
      "BELOW 18% RETURN RESERVE (16% SoC)"
    );
    expect(screen.getByTestId("wave-status-wave-zim-102")).toHaveTextContent(
      "SOLO DISPATCH BLOCKED"
    );

    // Attempting manual dispatch on sub-KES 250 wave with < 3 drops surfaces explicit alert
    fireEvent.click(screen.getByTestId("dispatch-wave-wave-zim-102"));
    expect(screen.getByTestId("dispatch-constraint-alert")).toHaveTextContent(
      /Hard Anti-Subsidy Gate/
    );

    // Switch to ODPC Section 35 HITL & Disputes tab
    fireEvent.click(screen.getByTestId("tower-tab-compliance"));
    expect(screen.getByTestId("hitl-card-hitl-cr-401")).toHaveTextContent(/DENI_OVERDUE_ELEVATED/);
    expect(screen.getByTestId("hitl-card-hitl-cr-401")).toHaveTextContent(/Maelezo ya Kiswahili/);

    const hitlInput = screen.getByLabelText("Review rationale for hitl-cr-401");
    fireEvent.change(hitlInput, { target: { value: "Cleared with 40% ceiling and Ratiba mandate" } });
    fireEvent.click(screen.getByTestId("approve-hitl-hitl-cr-401"));
    expect(screen.getByTestId("hitl-status-hitl-cr-401")).toHaveTextContent("APPROVED");

    // Verify Zero Biometric edge CCTV disclosure and approve refund
    expect(screen.getByTestId("dispute-card-disp-501")).toHaveTextContent(
      "Zero Biometric / Zero Facial Recognition Verified"
    );
    const disputeInput = screen.getByLabelText("Dispute note for disp-501");
    fireEvent.change(disputeInput, { target: { value: "Defect confirmed via sealed SHOPYEC1 clip" } });
    fireEvent.click(screen.getByTestId("refund-dispute-disp-501"));
    expect(screen.getByTestId("dispute-status-disp-501")).toHaveTextContent("REFUND_APPROVED");
    expect(screen.getByTestId("kpi-dispute-escrow")).toHaveTextContent("KES 0.00");
  });

  it("strictly avoids blinking/pulsing animations, gradients, or AI gimmicks", () => {
    const srcDir = path.resolve(__dirname, "../src");
    const files: string[] = [];
    const walk = (dir: string) => {
      for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, entry.name);
        if (entry.isDirectory()) walk(full);
        else if (/\.(ts|tsx|css)$/.test(entry.name)) files.push(full);
      }
    };
    walk(srcDir);
    expect(files.length).toBeGreaterThanOrEqual(8);
    for (const file of files) {
      validateUiCodeCompliance(fs.readFileSync(file, "utf-8"), path.basename(file));
    }
  });
});
