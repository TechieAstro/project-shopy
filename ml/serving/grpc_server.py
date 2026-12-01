"""High-concurrency gRPC serving endpoint for Phase 6 ML pipelines.

Exposes JSON-encoded gRPC unary methods under /shopy.ml.v1.MLInferenceService:
  - ForecastRestockCart
  - UnderwriteCredit
  - IngestClipTelemetry
Enforces Ed25519 service-token authentication headers and strict int-cent parsing.
"""

from __future__ import annotations

from concurrent import futures
import dataclasses
import hashlib
import json
import time
from typing import Any, Callable

import grpc
from nacl.signing import VerifyKey
from nacl.exceptions import BadSignatureError

from ml.common.money import MonetaryTypeError, require_kes_cents
from ml.credit_underwriting.hitl_queue import HITLComplianceQueue
from ml.credit_underwriting.underwriter import (
    MonotonicCreditScorecard,
    ProhibitedFeatureError,
    UnderwritingApplication,
)
from ml.demand_forecasting.forecaster import (
    SkuInventoryState,
    StochasticKadogoForecaster,
)
from ml.edge_cv_training.telemetry_bridge import (
    ClipMetadataRegistry,
    ClipVerificationError,
    ODPCComplianceError,
)


class _StrictJSONCodec:
    @staticmethod
    def loads(raw: bytes) -> dict[str, Any]:
        # Reject NaN / Infinity / arbitrary non-int monetary fields cleanly
        def reject_const(val: str) -> Any:
            raise ValueError(f"Invalid JSON numeric constant: {val}")

        obj = json.loads(raw.decode("utf-8"), parse_constant=reject_const)
        if not isinstance(obj, dict):
            raise ValueError("Payload root must be a JSON object")
        return obj

    @staticmethod
    def dumps(obj: Any) -> bytes:
        return json.dumps(obj, sort_keys=True, default=_json_default).encode("utf-8")


def _json_default(obj: Any) -> Any:
    if dataclasses.is_dataclass(obj) and not isinstance(obj, type):
        return dataclasses.asdict(obj)
    if hasattr(obj, "value"):
        return obj.value
    raise TypeError(f"Object of type {type(obj).__name__} is not JSON serializable")


def verify_service_headers(
    metadata: tuple[tuple[str, str | bytes], ...],
    *,
    method: str,
    payload: bytes,
    trusted_pubkeys: dict[str, bytes],
    max_skew_seconds: int = 300,
) -> str:
    md_map: dict[str, str] = {}
    for k, v in metadata:
        md_map[k.lower()] = v.decode("utf-8") if isinstance(v, bytes) else str(v)

    svc_id = md_map.get("x-shopy-service-id", "")
    ts_str = md_map.get("x-shopy-timestamp", "")
    sig_hex = md_map.get("x-shopy-signature", "")
    if not svc_id or not ts_str or not sig_hex:
        raise PermissionError("Missing zero-trust Ed25519 service headers")

    pubkey = trusted_pubkeys.get(svc_id)
    if pubkey is None:
        raise PermissionError(f"Unknown calling service identity: {svc_id}")

    try:
        ts = int(ts_str)
        sig = bytes.fromhex(sig_hex)
    except ValueError as exc:
        raise PermissionError("Malformed timestamp or Ed25519 signature hex") from exc

    if abs(int(time.time()) - ts) > max_skew_seconds:
        raise PermissionError("Service auth timestamp outside allowed skew window")

    body_sha = hashlib.sha256(payload).hexdigest()
    canonical = f"{svc_id}\n{ts}\n{method}\n{body_sha}".encode("utf-8")
    try:
        VerifyKey(pubkey).verify(canonical, sig)
    except BadSignatureError as exc:
        raise PermissionError("Invalid service Ed25519 request signature") from exc
    return svc_id


class MLInferenceServicer:
    """In-process & gRPC-backed Phase 6 model inference engine."""

    def __init__(
        self,
        *,
        forecaster: StochasticKadogoForecaster,
        scorecard: MonotonicCreditScorecard,
        clip_registry: ClipMetadataRegistry,
        trusted_service_pubkeys: dict[str, bytes] | None = None,
    ) -> None:
        self.forecaster = forecaster
        self.scorecard = scorecard
        self.clip_registry = clip_registry
        self.trusted_service_pubkeys = (
            dict(trusted_service_pubkeys) if trusted_service_pubkeys is not None else {}
        )

    def _authorize(self, method: str, request_bytes: bytes, context: grpc.ServicerContext) -> None:
        if not self.trusted_service_pubkeys:
            return
        try:
            verify_service_headers(
                tuple(context.invocation_metadata()),
                method=method,
                payload=request_bytes,
                trusted_pubkeys=self.trusted_service_pubkeys,
            )
        except PermissionError as exc:
            context.abort(grpc.StatusCode.UNAUTHENTICATED, str(exc))

    def forecast_restock_cart(
        self, request_bytes: bytes, context: grpc.ServicerContext
    ) -> bytes:
        method = "/shopy.ml.v1.MLInferenceService/ForecastRestockCart"
        self._authorize(method, request_bytes, context)
        try:
            req = _StrictJSONCodec.loads(request_bytes)
            duka_id = str(req["duka_id"])
            sku_states = [
                SkuInventoryState(
                    duka_id=duka_id,
                    sku_id=str(item["sku_id"]),
                    sku_name=str(item["sku_name"]),
                    parent_sku_id=item.get("parent_sku_id"),
                    conversion_factor=int(item.get("conversion_factor", 1)),
                    is_kadogo_fractional=bool(item.get("is_kadogo_fractional", False)),
                    on_hand_base_units=int(item["on_hand_base_units"]),
                    reserved_b2c_base_units=int(item.get("reserved_b2c_base_units", 0)),
                    lead_time_hours=int(item.get("lead_time_hours", 24)),
                    wholesale_pack_cents=item["wholesale_pack_cents"],
                    unit_cogs_cents=item["unit_cogs_cents"],
                    retail_price_cents=item["retail_price_cents"],
                    daily_sales_base_units=tuple(int(v) for v in item["daily_sales_base_units"]),
                    is_end_of_month_window=bool(item.get("is_end_of_month_window", False)),
                )
                for item in req["skus"]
            ]
            cart = self.forecaster.build_draft_restock_cart(duka_id, sku_states)
            return _StrictJSONCodec.dumps(cart)
        except (KeyError, ValueError, TypeError, MonetaryTypeError) as exc:
            context.abort(grpc.StatusCode.INVALID_ARGUMENT, str(exc))
            return b""

    def underwrite_credit(
        self, request_bytes: bytes, context: grpc.ServicerContext
    ) -> bytes:
        method = "/shopy.ml.v1.MLInferenceService/UnderwriteCredit"
        self._authorize(method, request_bytes, context)
        try:
            req = _StrictJSONCodec.loads(request_bytes)
            app = UnderwritingApplication.from_mapping(req)
            decision = self.scorecard.evaluate(app)
            require_kes_cents(decision.approved_principal_cents, "approved_principal_cents")
            return _StrictJSONCodec.dumps(decision)
        except (KeyError, ValueError, TypeError, MonetaryTypeError, ProhibitedFeatureError) as exc:
            context.abort(grpc.StatusCode.INVALID_ARGUMENT, str(exc))
            return b""

    def ingest_clip_telemetry(
        self, request_bytes: bytes, context: grpc.ServicerContext
    ) -> bytes:
        method = "/shopy.ml.v1.MLInferenceService/IngestClipTelemetry"
        self._authorize(method, request_bytes, context)
        try:
            req = _StrictJSONCodec.loads(request_bytes)
            envelope = bytes.fromhex(str(req["envelope_hex"]))
            pubkey = bytes.fromhex(str(req["expected_pubkey_hex"]))
            model_sha = str(req["model_sha256_hex"])
            retention_days = int(req.get("retention_days", 14))
            class_ids = tuple(int(c) for c in req.get("detected_class_ids", [1]))
            meta = self.clip_registry.ingest_encrypted_clip(
                envelope,
                expected_pubkey=pubkey,
                model_sha256_hex=model_sha,
                retention_days=retention_days,
                detected_class_ids=class_ids,
            )
            return _StrictJSONCodec.dumps(meta)
        except (KeyError, ValueError, ODPCComplianceError, ClipVerificationError) as exc:
            context.abort(grpc.StatusCode.INVALID_ARGUMENT, str(exc))
            return b""


def create_grpc_server(
    servicer: MLInferenceServicer,
    bind_addr: str = "127.0.0.1:0",
    max_workers: int = 8,
) -> tuple[grpc.Server, int]:
    """Create and bind an HTTP/2 gRPC server exposing /shopy.ml.v1.MLInferenceService."""
    server = grpc.server(futures.ThreadPoolExecutor(max_workers=max_workers))
    handlers = {
        "ForecastRestockCart": grpc.unary_unary_rpc_method_handler(
            servicer.forecast_restock_cart,
            request_deserializer=lambda b: b,
            response_serializer=lambda b: b,
        ),
        "UnderwriteCredit": grpc.unary_unary_rpc_method_handler(
            servicer.underwrite_credit,
            request_deserializer=lambda b: b,
            response_serializer=lambda b: b,
        ),
        "IngestClipTelemetry": grpc.unary_unary_rpc_method_handler(
            servicer.ingest_clip_telemetry,
            request_deserializer=lambda b: b,
            response_serializer=lambda b: b,
        ),
    }
    generic_handler = grpc.method_handlers_generic_handler(
        "shopy.ml.v1.MLInferenceService", handlers
    )
    server.add_generic_rpc_handlers((generic_handler,))
    port = server.add_insecure_port(bind_addr)
    return server, port


def make_signed_grpc_metadata(
    *,
    service_id: str,
    signing_key_seed_or_bytes: bytes,
    method: str,
    payload: bytes,
    timestamp_s: int | None = None,
) -> list[tuple[str, str]]:
    """Sign a gRPC request matching verify_service_headers / Phase 5 Go interceptor format."""
    from nacl.signing import SigningKey

    ts = int(time.time()) if timestamp_s is None else int(timestamp_s)
    sk = SigningKey(signing_key_seed_or_bytes[:32])
    body_sha = hashlib.sha256(payload).hexdigest()
    canonical = f"{service_id}\n{ts}\n{method}\n{body_sha}".encode("utf-8")
    sig_hex = sk.sign(canonical).signature.hex()
    return [
        ("x-shopy-service-id", service_id),
        ("x-shopy-timestamp", str(ts)),
        ("x-shopy-signature", sig_hex),
    ]
