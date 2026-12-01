"""Comprehensive statistical, cryptographic, ODPC & CAK compliance tests for Phase 6 ML."""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
import struct

import grpc
from nacl.signing import SigningKey
import numpy as np
import onnx
import onnxruntime as ort
import pytest

from ml.common.money import MonetaryTypeError, bps_of_cents_floor, format_kes_cents, require_kes_cents
from ml.credit_underwriting.hitl_queue import HITLComplianceQueue, HITLStatus
from ml.credit_underwriting.underwriter import (
    DecisionOutcome,
    MonotonicCreditScorecard,
    ProhibitedFeatureError,
    UnderwritingApplication,
)
from ml.demand_forecasting.croston_sba import (
    IntermittentPattern,
    classify_demand_pattern,
    croston_forecast,
    sba_forecast,
)
from ml.demand_forecasting.forecaster import (
    SkuInventoryState,
    StochasticKadogoForecaster,
    generate_zimmerman_sku_history,
)
from ml.edge_cv_training.export_int8_model import (
    BiometricModelForbiddenError,
    export_edge_cv_artifacts,
)
from ml.edge_cv_training.telemetry_bridge import (
    CIPHER_AES_256_GCM,
    CIPHER_CHACHA20_POLY1305,
    ClipMetadataRegistry,
    ClipVerificationError,
    ODPCComplianceError,
    decrypt_clip_in_ram_for_audit,
    seal_synthetic_clip_envelope,
)
from ml.serving.grpc_server import (
    MLInferenceServicer,
    create_grpc_server,
    make_signed_grpc_metadata,
)


def test_integer_cent_money_strictness() -> None:
    assert require_kes_cents(25_000) == 25_000
    assert format_kes_cents(125_050) == "KES 1,250.50"
    assert bps_of_cents_floor(100_000, 4_500) == 45_000

    with pytest.raises(MonetaryTypeError):
        require_kes_cents(250.00)  # type: ignore[arg-type]
    with pytest.raises(MonetaryTypeError):
        require_kes_cents(True)  # type: ignore[arg-type]
    with pytest.raises(ValueError):
        require_kes_cents(-1)


def test_croston_and_sba_intermittent_demand_calibration() -> None:
    rng = np.random.default_rng(777)
    alpha = 0.25

    # Lumpy kadogo demand: Bernoulli p=0.22 hits of random burst [2..12]
    p_hit = 0.22
    mean_burst = 6.0
    true_rate = p_hit * mean_burst

    croston_errs = []
    sba_errs = []
    for _ in range(120):
        series = [
            int(rng.integers(2, 11)) if rng.random() < p_hit else 0
            for _ in range(60)
        ]
        c_est = croston_forecast(series, alpha_size=alpha, alpha_interval=alpha)
        s_est = sba_forecast(series, alpha_size=alpha, alpha_interval=alpha)
        assert c_est.pattern in (IntermittentPattern.INTERMITTENT, IntermittentPattern.LUMPY)
        # SBA explicitly applies (1 - alpha/2) debiasing factor relative to Croston
        assert pytest.approx(s_est.demand_rate_per_day, rel=1e-9) == (1.0 - alpha / 2.0) * c_est.demand_rate_per_day
        croston_errs.append(c_est.demand_rate_per_day - true_rate)
        sba_errs.append(s_est.demand_rate_per_day - true_rate)

    # Empirical positive bias is reduced by SBA vs classical Croston
    assert abs(float(np.mean(sba_errs))) <= abs(float(np.mean(croston_errs))) + 0.08
    _, _, smooth_pat = classify_demand_pattern([5, 6, 5, 6, 5, 6, 5, 6])
    assert smooth_pat == IntermittentPattern.SMOOTH


def test_stochastic_kadogo_forecaster_distributions_and_b2b_cart() -> None:
    forecaster = StochasticKadogoForecaster.train_default(seed=202612)

    low_stock_kadogo = SkuInventoryState(
        duka_id="duka-zim-001",
        sku_id="sku-sugar-500g",
        sku_name="Kabras Sugar 500g Kadogo Scoop",
        parent_sku_id="sku-sugar-50kg-sack",
        conversion_factor=100,
        is_kadogo_fractional=True,
        on_hand_base_units=6,
        reserved_b2c_base_units=2,
        lead_time_hours=24,
        wholesale_pack_cents=650_000,  # KES 6,500.00 per 50kg sack
        unit_cogs_cents=6_500,
        retail_price_cents=8_000,
        daily_sales_base_units=(0, 8, 0, 0, 12, 0, 5, 0, 0, 9, 0, 6, 0, 11, 0, 0, 10, 0, 7, 0, 8),
        is_end_of_month_window=True,
    )
    well_stocked_milk = SkuInventoryState(
        duka_id="duka-zim-001",
        sku_id="sku-milk-500ml",
        sku_name="Brookside Milk 500ml",
        parent_sku_id="sku-milk-crate-12",
        conversion_factor=12,
        is_kadogo_fractional=False,
        on_hand_base_units=120,
        reserved_b2c_base_units=0,
        lead_time_hours=12,
        wholesale_pack_cents=60_000,
        unit_cogs_cents=5_000,
        retail_price_cents=6_000,
        daily_sales_base_units=(3, 4, 2, 3, 4, 3, 2, 3, 4, 3, 3, 2, 4, 3),
    )

    f_kadogo = forecaster.predict_sku(low_stock_kadogo)
    assert 0.0 <= f_kadogo.dist_48h.stockout_probability <= 1.0
    assert f_kadogo.dist_48h.stockout_probability > 0.25
    assert f_kadogo.dist_72h.stockout_probability >= f_kadogo.dist_48h.stockout_probability - 1e-6
    assert f_kadogo.dist_48h.p10_units <= f_kadogo.dist_48h.p50_units <= f_kadogo.dist_48h.p90_units <= f_kadogo.dist_48h.p95_units
    total_pmf_48 = sum(p for _, p in f_kadogo.dist_48h.unit_probabilities) + f_kadogo.dist_48h.pmf_tail_truncated_mass
    assert pytest.approx(total_pmf_48, abs=1e-3) == 1.0
    assert f_kadogo.safety_stock_base_units >= 1
    assert f_kadogo.restock_recommended is True

    cart = forecaster.build_draft_restock_cart("duka-zim-001", [low_stock_kadogo, well_stocked_milk])
    assert len(cart.items) == 1
    line = cart.items[0]
    assert line.order_sku_id == "sku-sugar-50kg-sack"
    assert isinstance(line.line_total_cents, int)
    assert isinstance(cart.subtotal_cents, int)
    assert line.line_total_cents == line.recommended_packs * line.unit_pack_cents
    assert cart.subtotal_cents == sum(i.line_total_cents for i in cart.items)


def test_credit_underwriting_monotonicity_treeshap_odpc_sec35_and_hitl() -> None:
    queue = HITLComplianceQueue()
    scorecard = MonotonicCreditScorecard.train_default(hitl_queue=queue, seed=202612)

    strong_app = UnderwritingApplication(
        duka_id="duka-zim-010",
        linked_b2b_order_id="b2b-order-001",
        requested_principal_cents=8_000_000,  # KES 80,000
        verified_14d_cogs_cents=20_000_000,   # KES 200,000
        pos_scan_count_14d=1120,
        active_pos_days_14d=14,
        stock_turn_consistency_bps=9_300,
        deni_recovery_rate_bps=9_600,
        deni_overdue_30d_bps=200,
        b2b_on_time_settlement_bps=9_800,
        stockout_events_14d=0,
        unreconciled_till_anomalies_14d=0,
    )
    borderline_app = UnderwritingApplication(
        duka_id="duka-zim-011",
        linked_b2b_order_id="b2b-order-002",
        requested_principal_cents=3_000_000,
        verified_14d_cogs_cents=8_000_000,
        pos_scan_count_14d=240,
        active_pos_days_14d=10,
        stock_turn_consistency_bps=6_100,
        deni_recovery_rate_bps=7_400,
        deni_overdue_30d_bps=1_800,
        b2b_on_time_settlement_bps=7_800,
        stockout_events_14d=3,
        unreconciled_till_anomalies_14d=0,
    )
    high_risk_app = UnderwritingApplication(
        duka_id="duka-zim-012",
        linked_b2b_order_id="b2b-order-003",
        requested_principal_cents=2_500_000,
        verified_14d_cogs_cents=5_000_000,
        pos_scan_count_14d=80,
        active_pos_days_14d=6,
        stock_turn_consistency_bps=3_500,
        deni_recovery_rate_bps=4_800,
        deni_overdue_30d_bps=4_200,
        b2b_on_time_settlement_bps=5_200,
        stockout_events_14d=6,
        unreconciled_till_anomalies_14d=2,
    )

    # 1. Exact TreeSHAP additive consistency check across all tiers
    for app in (strong_app, borderline_app, high_risk_app):
        res = scorecard.evaluate(app, now_epoch_s=1_796_120_000)
        assert res.shap_additive_error < 1e-6
        assert pytest.approx(
            res.base_log_odds + sum(res.shap_values_by_feature.values()), abs=1e-6
        ) == res.predicted_log_odds
        # Closed-loop 40-50% COGS cap and ZERO cash loan invariant
        assert res.disbursement_mode == "CLOSED_LOOP_PRODUCER_B2B_ONLY"
        assert res.cash_disbursement_cents == 0
        assert 4_000 <= res.cap_bps <= 5_000
        assert res.approved_principal_cents <= (app.verified_14d_cogs_cents // 2)
        assert res.approved_principal_cents <= res.credit_ceiling_cents
        assert "Sababu kuu:" in res.explanation_sw
        assert "Primary drivers:" in res.explanation_en

    res_strong = scorecard.evaluate(strong_app, now_epoch_s=1_796_120_000)
    res_high = scorecard.evaluate(high_risk_app, now_epoch_s=1_796_120_100)
    assert res_strong.outcome == DecisionOutcome.APPROVED
    assert res_strong.hitl_required is False
    assert res_high.outcome == DecisionOutcome.ADVERSE_DECLINED
    assert res_high.approved_principal_cents == 0
    assert res_high.hitl_required is True
    assert res_high.hitl_ticket is not None
    assert res_high.hitl_ticket.status == HITLStatus.PENDING_24H
    assert res_high.hitl_ticket.sla_deadline_epoch_s == 1_796_120_100 + 86_400

    # 2. Monotonicity check: worsening deni recovery / scan rate never lowers PD; improving never raises PD
    worse_deni = UnderwritingApplication(**{**strong_app.__dict__, "deni_recovery_rate_bps": 5_000})
    better_scans = UnderwritingApplication(**{**borderline_app.__dict__, "pos_scan_count_14d": 980})
    assert scorecard.predict_pd(worse_deni) >= scorecard.predict_pd(strong_app) - 1e-12
    assert scorecard.predict_pd(better_scans) <= scorecard.predict_pd(borderline_app) + 1e-12

    # 3. 24-hour HITL Appeal, Overdue Detection & Resolution
    ticket_id = res_high.hitl_ticket.ticket_id
    queue.record_merchant_appeal(ticket_id, "Supplier restock invoices uploaded post-holiday.")
    overdue_ids = [t.ticket_id for t in queue.list_overdue(1_796_120_100 + 86_401)]
    assert ticket_id in overdue_ids
    resolved = queue.resolve(
        ticket_id,
        disposition=HITLStatus.UPHELD,
        reviewer_id="risk-officer-ke-004",
        rationale="Reviewed till anomaly logs; awaiting physical stock count clearance.",
        now_epoch_s=1_796_125_000,
    )
    assert resolved.status == HITLStatus.UPHELD
    assert ticket_id not in [t.ticket_id for t in queue.list_pending()]


def test_prohibited_personal_and_cak_features_rejected() -> None:
    base_payload = {
        "duka_id": "duka-zim-020",
        "linked_b2b_order_id": "order-b2b-99",
        "requested_principal_cents": 1_000_000,
        "verified_14d_cogs_cents": 4_000_000,
        "pos_scan_count_14d": 300,
        "active_pos_days_14d": 12,
        "stock_turn_consistency_bps": 8_000,
        "deni_recovery_rate_bps": 9_000,
        "deni_overdue_30d_bps": 500,
        "b2b_on_time_settlement_bps": 9_200,
    }
    for bad_key in (
        "phonebook_contacts",
        "contact_list_size",
        "sms_inbox_tokens",
        "gender",
        "ethnicity",
        "rival_duka_price_cents",
        "arbitrary_extra_feature",
    ):
        payload = {**base_payload, bad_key: 42}
        with pytest.raises(ProhibitedFeatureError):
            UnderwritingApplication.from_mapping(payload)


def test_edge_cv_int8_onnx_export_and_odpc_clip_bridge(tmp_path: Path) -> None:
    # 1. Biometric classes MUST be rejected at export time
    with pytest.raises(BiometricModelForbiddenError):
        export_edge_cv_artifacts(
            tmp_path / "bad_export",
            classes={1: "SHELF_MOTION", 99: "FACE_BIOMETRIC"},
        )
    with pytest.raises(BiometricModelForbiddenError):
        export_edge_cv_artifacts(
            tmp_path / "bad_export_label",
            classes={1: "facial_recognition_detector"},
        )

    # 2. Export real INT8 ONNX + SHOPYCV1 + calibration manifest
    artifacts = export_edge_cv_artifacts(tmp_path / "models")
    assert artifacts.onnx_path.exists()
    assert artifacts.shopycv1_path.exists()
    assert artifacts.manifest_path.exists()
    assert len(artifacts.shopycv1_path.read_bytes()) == 70
    assert artifacts.calibration_mae < 0.05

    loaded_model = onnx.load(str(artifacts.onnx_path))
    onnx.checker.check_model(loaded_model)
    assert [n.op_type for n in loaded_model.graph.node] == [
        "QLinearConv",
        "QLinearConv",
        "DequantizeLinear",
    ]
    sess = ort.InferenceSession(str(artifacts.onnx_path), providers=["CPUExecutionProvider"])
    quiet = np.zeros((1, 1, 120, 160), dtype=np.uint8)
    motion = np.zeros((1, 1, 120, 160), dtype=np.uint8)
    motion[0, 0, 40:64, 60:88] = 110
    hm_quiet = sess.run(None, {"luma_delta_u8": quiet})[0]
    hm_motion = sess.run(None, {"luma_delta_u8": motion})[0]
    assert float(np.max(hm_motion)) > float(np.max(hm_quiet)) + 0.3

    manifest = json.loads(artifacts.manifest_path.read_text(encoding="utf-8"))
    assert manifest["biometric_facial_recognition"] is False
    assert manifest["retention_days_allowed_range"] == [14, 30]

    # 3. Telemetry Bridge: SHOPYEC1 Ed25519ph verification, AES-GCM/ChaCha20 RAM decrypt & 14-30d purge
    seed = bytes(range(32))
    sk = SigningKey(seed)
    sk_64 = seed + bytes(sk.verify_key)
    pubkey = bytes(sk.verify_key)
    enc_key = hashlib.sha256(b"shopy-duka-clip-aes-key").digest()
    fake_h264 = b"\x00\x00\x00\x01\x65" + b"ENCRYPTED_FRAME_PAYLOAD" * 8

    base_ts = 1_796_000_000_000
    env_aes = seal_synthetic_clip_envelope(
        duka_id="duka-zim-007",
        camera_id="cam-till-01",
        event_id=101,
        clip_start_ms=base_ts - 3_000,
        clip_end_ms=base_ts + 7_000,
        created_at_ms=base_ts + 7_001,
        plaintext_h264=fake_h264,
        enc_key=enc_key,
        ed25519_seckey_64=sk_64,
        use_chacha20=False,
    )
    env_chacha = seal_synthetic_clip_envelope(
        duka_id="duka-zim-007",
        camera_id="cam-till-01",
        event_id=102,
        clip_start_ms=base_ts + 10_000,
        clip_end_ms=base_ts + 19_000,
        created_at_ms=base_ts + 19_001,
        plaintext_h264=fake_h264,
        enc_key=enc_key,
        ed25519_seckey_64=sk_64,
        use_chacha20=True,
    )

    registry = ClipMetadataRegistry(trusted_model_sha256={artifacts.onnx_sha256_hex})
    m1 = registry.ingest_encrypted_clip(
        env_aes,
        expected_pubkey=pubkey,
        model_sha256_hex=artifacts.onnx_sha256_hex,
        retention_days=14,
        detected_class_ids=(1, 3),
    )
    m2 = registry.ingest_encrypted_clip(
        env_chacha,
        expected_pubkey=pubkey,
        model_sha256_hex=artifacts.onnx_sha256_hex,
        retention_days=14,
        detected_class_ids=(2,),
    )
    assert m1.cipher_id == CIPHER_AES_256_GCM
    assert m2.cipher_id == CIPHER_CHACHA20_POLY1305
    assert decrypt_clip_in_ram_for_audit(env_aes, enc_key=enc_key, expected_pubkey=pubkey) == fake_h264
    assert decrypt_clip_in_ram_for_audit(env_chacha, enc_key=enc_key, expected_pubkey=pubkey) == fake_h264

    # Reject plaintext Annex-B, out-of-range retention, biometric class 99, & tampered envelope
    with pytest.raises(ODPCComplianceError):
        registry.ingest_encrypted_clip(
            fake_h264 * 4,
            expected_pubkey=pubkey,
            model_sha256_hex=artifacts.onnx_sha256_hex,
            retention_days=14,
        )
    with pytest.raises(ODPCComplianceError):
        registry.ingest_encrypted_clip(
            env_aes,
            expected_pubkey=pubkey,
            model_sha256_hex=artifacts.onnx_sha256_hex,
            retention_days=45,
        )
    with pytest.raises(ODPCComplianceError):
        registry.ingest_encrypted_clip(
            env_aes,
            expected_pubkey=pubkey,
            model_sha256_hex=artifacts.onnx_sha256_hex,
            retention_days=14,
            detected_class_ids=(99,),
        )
    tampered = bytearray(env_aes)
    tampered[-1] ^= 0xFF
    with pytest.raises(ClipVerificationError):
        registry.ingest_encrypted_clip(
            bytes(tampered),
            expected_pubkey=pubkey,
            model_sha256_hex=artifacts.onnx_sha256_hex,
            retention_days=14,
        )

    # Automated 14-day purge preserves dispute-pinned event 102 while removing unpinned event 101
    after_15_days = base_ts + 15 * 86_400_000
    purged = registry.sweep_expired_clips(after_15_days, pinned_dispute_event_ids={102})
    assert [p.event_id for p in purged] == [101]
    assert registry.active_count == 1
    purged_after_dispute_close = registry.sweep_expired_clips(after_15_days)
    assert [p.event_id for p in purged_after_dispute_close] == [102]
    assert registry.active_count == 0


def test_grpc_ml_serving_with_ed25519_auth_and_zero_float_cents(tmp_path: Path) -> None:
    artifacts = export_edge_cv_artifacts(tmp_path / "grpc_models")
    forecaster = StochasticKadogoForecaster.train_default(seed=202612)
    scorecard = MonotonicCreditScorecard.train_default(seed=202612)
    clip_registry = ClipMetadataRegistry(trusted_model_sha256={artifacts.onnx_sha256_hex})

    svc_seed = bytes([9] * 32)
    svc_sk = SigningKey(svc_seed)
    svc_pub = bytes(svc_sk.verify_key)

    servicer = MLInferenceServicer(
        forecaster=forecaster,
        scorecard=scorecard,
        clip_registry=clip_registry,
        trusted_service_pubkeys={"rust-core-escrow": svc_pub},
    )
    server, port = create_grpc_server(servicer, bind_addr="127.0.0.1:0")
    server.start()
    try:
        channel = grpc.insecure_channel(f"127.0.0.1:{port}")
        forecast_rpc = channel.unary_unary(
            "/shopy.ml.v1.MLInferenceService/ForecastRestockCart",
            request_serializer=lambda b: b,
            response_deserializer=lambda b: b,
        )
        credit_rpc = channel.unary_unary(
            "/shopy.ml.v1.MLInferenceService/UnderwriteCredit",
            request_serializer=lambda b: b,
            response_deserializer=lambda b: b,
        )

        # Unauthenticated call fails cleanly
        with pytest.raises(grpc.RpcError) as exc_unauth:
            credit_rpc(b"{}")
        assert exc_unauth.value.code() == grpc.StatusCode.UNAUTHENTICATED

        # Signed call with floating-point currency is rejected
        bad_credit_req = json.dumps(
            {
                "duka_id": "duka-1",
                "linked_b2b_order_id": "ord-1",
                "requested_principal_cents": 25000.5,
                "verified_14d_cogs_cents": 500000,
                "pos_scan_count_14d": 400,
                "active_pos_days_14d": 14,
                "stock_turn_consistency_bps": 8500,
                "deni_recovery_rate_bps": 9200,
                "deni_overdue_30d_bps": 300,
                "b2b_on_time_settlement_bps": 9500,
            }
        ).encode("utf-8")
        md_bad = make_signed_grpc_metadata(
            service_id="rust-core-escrow",
            signing_key_seed_or_bytes=svc_seed,
            method="/shopy.ml.v1.MLInferenceService/UnderwriteCredit",
            payload=bad_credit_req,
        )
        with pytest.raises(grpc.RpcError) as exc_bad_money:
            credit_rpc(bad_credit_req, metadata=md_bad)
        assert exc_bad_money.value.code() == grpc.StatusCode.INVALID_ARGUMENT

        # Valid signed forecast & credit calls succeed
        valid_forecast_req = json.dumps(
            {
                "duka_id": "duka-zim-055",
                "skus": [
                    {
                        "sku_id": "sku-oil-scoop",
                        "sku_name": "FreshFri Kadogo 100ml",
                        "parent_sku_id": "sku-oil-20l",
                        "conversion_factor": 200,
                        "is_kadogo_fractional": True,
                        "on_hand_base_units": 5,
                        "reserved_b2c_base_units": 0,
                        "wholesale_pack_cents": 440_000,
                        "unit_cogs_cents": 2_200,
                        "retail_price_cents": 3_000,
                        "daily_sales_base_units": [0, 12, 0, 8, 10, 0, 14, 0, 9, 11, 0, 15, 0, 10],
                    }
                ],
            }
        ).encode("utf-8")
        md_fc = make_signed_grpc_metadata(
            service_id="rust-core-escrow",
            signing_key_seed_or_bytes=svc_seed,
            method="/shopy.ml.v1.MLInferenceService/ForecastRestockCart",
            payload=valid_forecast_req,
        )
        cart_resp = json.loads(forecast_rpc(valid_forecast_req, metadata=md_fc).decode("utf-8"))
        assert cart_resp["duka_id"] == "duka-zim-055"
        assert isinstance(cart_resp["subtotal_cents"], int)
        assert cart_resp["subtotal_cents"] > 0

        valid_credit_req = json.dumps(
            {
                "duka_id": "duka-zim-055",
                "linked_b2b_order_id": "ord-b2b-055",
                "requested_principal_cents": 2_000_000,
                "verified_14d_cogs_cents": 10_000_000,
                "pos_scan_count_14d": 950,
                "active_pos_days_14d": 14,
                "stock_turn_consistency_bps": 9_100,
                "deni_recovery_rate_bps": 9_400,
                "deni_overdue_30d_bps": 150,
                "b2b_on_time_settlement_bps": 9_700,
            }
        ).encode("utf-8")
        md_cr = make_signed_grpc_metadata(
            service_id="rust-core-escrow",
            signing_key_seed_or_bytes=svc_seed,
            method="/shopy.ml.v1.MLInferenceService/UnderwriteCredit",
            payload=valid_credit_req,
        )
        credit_resp = json.loads(credit_rpc(valid_credit_req, metadata=md_cr).decode("utf-8"))
        assert credit_resp["cash_disbursement_cents"] == 0
        assert credit_resp["shap_additive_error"] < 1e-6

        # Test IngestClipTelemetry RPC end-to-end
        clip_rpc = channel.unary_unary(
            "/shopy.ml.v1.MLInferenceService/IngestClipTelemetry",
            request_serializer=lambda b: b,
            response_deserializer=lambda b: b,
        )
        cam_seed = bytes(range(32))
        cam_sk = SigningKey(cam_seed)
        clip_env = seal_synthetic_clip_envelope(
            duka_id="duka-zim-055",
            camera_id="cam-till-01",
            event_id=901,
            clip_start_ms=1_796_200_000_000,
            clip_end_ms=1_796_200_010_000,
            created_at_ms=1_796_200_010_001,
            plaintext_h264=b"\x00\x00\x00\x01\x65ENCRYPTED_CLIP_RPC",
            enc_key=hashlib.sha256(b"rpc-clip-key").digest(),
            ed25519_seckey_64=cam_seed + bytes(cam_sk.verify_key),
        )
        clip_req = json.dumps(
            {
                "envelope_hex": clip_env.hex(),
                "expected_pubkey_hex": bytes(cam_sk.verify_key).hex(),
                "model_sha256_hex": artifacts.onnx_sha256_hex,
                "retention_days": 21,
                "detected_class_ids": [1, 2],
            }
        ).encode("utf-8")
        md_clip = make_signed_grpc_metadata(
            service_id="rust-core-escrow",
            signing_key_seed_or_bytes=svc_seed,
            method="/shopy.ml.v1.MLInferenceService/IngestClipTelemetry",
            payload=clip_req,
        )
        clip_resp = json.loads(clip_rpc(clip_req, metadata=md_clip).decode("utf-8"))
        assert clip_resp["retention_days"] == 21
        assert clip_resp["event_id"] == 901
    finally:
        server.stop(grace=0)


def test_forecaster_holdout_calibration_and_credit_ceiling_cap() -> None:
    samples = generate_zimmerman_sku_history(seed=202612, n_skus=200)
    train_samples, holdout_samples = samples[:150], samples[150:]
    forecaster = StochasticKadogoForecaster(random_state=42).fit(train_samples)

    maes_model = []
    maes_mean_baseline = []
    train_mean_48 = float(np.mean([s.target_48h_units for s in train_samples]))
    for smp in holdout_samples:
        pred = forecaster.predict_sku(smp.state)
        maes_model.append(abs(pred.dist_48h.mean_demand_units - smp.target_48h_units))
        maes_mean_baseline.append(abs(train_mean_48 - smp.target_48h_units))

    assert float(np.mean(maes_model)) < float(np.mean(maes_mean_baseline)) * 0.65

    # Verify credit ceiling clamps over-requested loan and queues 24h HITL review
    scorecard = MonotonicCreditScorecard.train_default(seed=202612)
    capped_app = UnderwritingApplication(
        duka_id="duka-zim-099",
        linked_b2b_order_id="b2b-capped-099",
        requested_principal_cents=12_000_000,  # Above 50% of 10M COGS
        verified_14d_cogs_cents=10_000_000,
        pos_scan_count_14d=1150,
        active_pos_days_14d=14,
        stock_turn_consistency_bps=9_400,
        deni_recovery_rate_bps=9_700,
        deni_overdue_30d_bps=100,
        b2b_on_time_settlement_bps=9_800,
    )
    capped_res = scorecard.evaluate(capped_app, now_epoch_s=1_796_200_000)
    assert capped_res.outcome == DecisionOutcome.APPROVED_CAPPED
    assert capped_res.approved_principal_cents == capped_res.credit_ceiling_cents
    assert capped_res.approved_principal_cents <= (capped_app.verified_14d_cogs_cents // 2)
    assert capped_res.hitl_required is True
    assert capped_res.hitl_ticket is not None
