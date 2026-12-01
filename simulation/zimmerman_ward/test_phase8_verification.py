"""Pytest verification of Zimmerman Ward Phase 8 observed telemetry & H1-H5 gates."""

from __future__ import annotations

import json
from pathlib import Path

RESULTS_PATH = Path(__file__).resolve().parent / "phase8_observed_results.json"
REPORT_PATH = Path(__file__).resolve().parents[2] / "docs" / "audit" / "ZIMMERMAN_SIMULATION_REPORT.md"


def test_phase8_observed_telemetry_and_h1_to_h5() -> None:
    assert RESULTS_PATH.exists(), "Run run_phase8_suite.py before pytest verification"
    data = json.loads(RESULTS_PATH.read_text(encoding="utf-8"))

    rust = data["rust_metrics"]
    ue = rust["unit_economics"]
    chaos = rust["chaos_checks"]
    ml = data["ml_metrics"]
    pg = data["pg_rls"]

    assert rust["dukas_mapped"] == 150
    assert rust["b2c_orders_simulated"] == 700
    assert rust["ev_riders_active"] == 20
    assert rust["ev_max_observed_payload_grams"] <= 230_000
    assert rust["ev_max_observed_volume_ml"] <= 70_000
    assert rust["ev_min_observed_soc_pct"] >= 18.0

    # Invariants
    assert chaos["double_entry_global_sum_cents"] == 0
    assert chaos["merkle_audit_chain_verified"] is True
    assert chaos["solo_sub250_routing_held_ok"] is True
    assert chaos["solo_sub250_escrow_rejected_ok"] is True
    assert chaos["cash_credit_diversion_rejected_ok"] is True
    assert chaos["cak_rrp_matching_invariant_ok"] is True
    assert pg["pg_rls_cross_duka_isolated"] is True

    # H1 - H5 Pilot Gates
    assert ue["h1_price_compression_pct"] >= 10.0
    assert ue["h1_duka_gross_margin_pct"] >= 15.0
    assert ml["h2_onboarding_pct"] >= 60.0
    assert ml["h2_retention_60d_pct"] >= 75.0
    assert ue["peak_wave_avg_drops_per_loop"] >= 2.8
    assert ue["sub_250_net_contribution_margin_cents"] >= 300
    assert ml["h4_approved_facilities"] >= 50
    assert ml["h4_ontime_repayment_pct"] >= 97.5
    assert ml["h4_par30_pct"] < 2.5
    assert ml["h5_shrinkage_variance_reduction_pct"] >= 40.0
    assert ml["h5_edge_cv_14d_purge_pin_ok"] is True

    # All cross-language test suites passed
    assert len(data["suites"]) == 16
    assert all(s["passed"] for s in data["suites"])
    assert REPORT_PATH.exists()
