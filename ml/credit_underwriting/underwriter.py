"""Explainable Closed-Loop Inventory Credit Underwriting (ODPC Section 35).

Monotonic LightGBM Scorecard + exact TreeSHAP explanations in English and
natural Kenyan business Kiswahili, zero phonebook/personal features firewall,
40-50% 14-day POS COGS ceiling in exact integer KES cents, zero cash loan
enforcement, and automatic 24-hour HITL compliance queueing.
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum
import math
import re
from typing import Any, Iterable, Mapping, Sequence

import lightgbm as lgb
import numpy as np
import shap

from ml.common.money import (
    CREDIT_MAX_CAP_BPS,
    CREDIT_MIN_CAP_BPS,
    bps_of_cents_floor,
    format_kes_cents,
    require_kes_cents,
)
from ml.credit_underwriting.hitl_queue import HITLComplianceQueue, HITLReviewTicket


class ProhibitedFeatureError(ValueError):
    """Raised when forbidden personal, biometric, or CAK Section 21(4) data is supplied."""


class DecisionOutcome(str, Enum):
    APPROVED = "APPROVED"
    APPROVED_CAPPED = "APPROVED_CAPPED"
    BORDERLINE_REVIEW = "BORDERLINE_REVIEW"
    ADVERSE_DECLINED = "ADVERSE_DECLINED"


# Strict whitelist of permitted commercial telemetry features (order matters for model + TreeSHAP)
FEATURE_NAMES: tuple[str, ...] = (
    "pos_scans_per_day",
    "log1p_cogs_kes",
    "active_pos_days_14d",
    "stock_turn_consistency_bps",
    "deni_recovery_rate_bps",
    "deni_overdue_30d_bps",
    "b2b_on_time_settlement_bps",
    "stockout_events_14d",
    "unreconciled_till_anomalies_14d",
)

# LightGBM monotonicity constraints matching domain financial risk direction on PD
# -1 => higher value MUST NOT increase Probability of Default
# +1 => higher value MUST NOT decrease Probability of Default
MONOTONE_CONSTRAINTS: tuple[int, ...] = (-1, -1, -1, -1, -1, 1, -1, 1, 1)

PROHIBITED_FEATURE_PATTERNS: tuple[re.Pattern[str], ...] = (
    re.compile(r"phone[_]?book", re.IGNORECASE),
    re.compile(r"contact[_]?(list|count|names?|numbers?|graph)?", re.IGNORECASE),
    re.compile(r"call[_]?logs?", re.IGNORECASE),
    re.compile(r"sms[_]?(inbox|body|messages?)", re.IGNORECASE),
    re.compile(r"social[_]?(graph|network)", re.IGNORECASE),
    re.compile(r"installed[_]?apps?", re.IGNORECASE),
    re.compile(r"(gender|sex|ethnic|tribe|religion|marital|political|age)", re.IGNORECASE),
    re.compile(r"(biometric|face[_]?id|facial|fingerprint)", re.IGNORECASE),
    re.compile(r"rival[_]?(duka|price|margin)", re.IGNORECASE),
)

ALLOWED_INPUT_KEYS: frozenset[str] = frozenset(
    {
        "duka_id",
        "linked_b2b_order_id",
        "requested_principal_cents",
        "verified_14d_cogs_cents",
        "pos_scan_count_14d",
        "active_pos_days_14d",
        "stock_turn_consistency_bps",
        "deni_recovery_rate_bps",
        "deni_overdue_30d_bps",
        "b2b_on_time_settlement_bps",
        "stockout_events_14d",
        "unreconciled_till_anomalies_14d",
    }
)


def assert_no_prohibited_features(keys: Iterable[str]) -> None:
    """Enforce zero phonebook/personal/antitrust features at ingestion boundaries."""
    for key in keys:
        k_str = str(key).strip()
        for pat in PROHIBITED_FEATURE_PATTERNS:
            if pat.search(k_str):
                raise ProhibitedFeatureError(
                    f"Prohibited ODPC/CAK feature detected and rejected: '{k_str}'"
                )
        if k_str not in ALLOWED_INPUT_KEYS:
            raise ProhibitedFeatureError(
                f"Unregistered underwriting feature '{k_str}' is excluded by strict ODPC whitelist"
            )


@dataclass(frozen=True)
class UnderwritingApplication:
    duka_id: str
    linked_b2b_order_id: str
    requested_principal_cents: int
    verified_14d_cogs_cents: int
    pos_scan_count_14d: int
    active_pos_days_14d: int
    stock_turn_consistency_bps: int
    deni_recovery_rate_bps: int
    deni_overdue_30d_bps: int
    b2b_on_time_settlement_bps: int
    stockout_events_14d: int = 0
    unreconciled_till_anomalies_14d: int = 0

    def __post_init__(self) -> None:
        if not self.duka_id or not self.linked_b2b_order_id:
            raise ValueError("duka_id and linked_b2b_order_id must be non-empty")
        require_kes_cents(self.requested_principal_cents, "requested_principal_cents")
        require_kes_cents(self.verified_14d_cogs_cents, "verified_14d_cogs_cents")
        if self.requested_principal_cents <= 0:
            raise ValueError("requested_principal_cents must be > 0")
        if self.pos_scan_count_14d < 0:
            raise ValueError("pos_scan_count_14d must be >= 0")
        if not (0 <= self.active_pos_days_14d <= 14):
            raise ValueError("active_pos_days_14d must be in [0, 14]")
        for name in (
            "stock_turn_consistency_bps",
            "deni_recovery_rate_bps",
            "deni_overdue_30d_bps",
            "b2b_on_time_settlement_bps",
        ):
            val = getattr(self, name)
            if isinstance(val, bool) or not isinstance(val, int) or not (0 <= val <= 10_000):
                raise ValueError(f"{name} must be integer bps in [0, 10000], got {val!r}")
        if self.stockout_events_14d < 0 or self.unreconciled_till_anomalies_14d < 0:
            raise ValueError("stockout_events_14d and anomalies must be >= 0")

    @classmethod
    def from_mapping(cls, payload: Mapping[str, Any]) -> "UnderwritingApplication":
        assert_no_prohibited_features(payload.keys())
        return cls(
            duka_id=str(payload["duka_id"]),
            linked_b2b_order_id=str(payload["linked_b2b_order_id"]),
            requested_principal_cents=payload["requested_principal_cents"],
            verified_14d_cogs_cents=payload["verified_14d_cogs_cents"],
            pos_scan_count_14d=int(payload["pos_scan_count_14d"]),
            active_pos_days_14d=int(payload["active_pos_days_14d"]),
            stock_turn_consistency_bps=int(payload["stock_turn_consistency_bps"]),
            deni_recovery_rate_bps=int(payload["deni_recovery_rate_bps"]),
            deni_overdue_30d_bps=int(payload["deni_overdue_30d_bps"]),
            b2b_on_time_settlement_bps=int(payload["b2b_on_time_settlement_bps"]),
            stockout_events_14d=int(payload.get("stockout_events_14d", 0)),
            unreconciled_till_anomalies_14d=int(payload.get("unreconciled_till_anomalies_14d", 0)),
        )


@dataclass(frozen=True)
class ShapReasonDriver:
    feature: str
    code: str
    direction: str  # "RISK_INCREASING" | "RISK_REDUCING"
    shap_log_odds: float
    feature_value: float
    reason_en: str
    reason_sw: str


@dataclass(frozen=True)
class CreditDecisionResult:
    duka_id: str
    linked_b2b_order_id: str
    outcome: DecisionOutcome
    disbursement_mode: str
    cash_disbursement_cents: int
    verified_14d_cogs_cents: int
    cap_bps: int
    credit_ceiling_cents: int
    approved_principal_cents: int
    predicted_pd: float
    base_log_odds: float
    predicted_log_odds: float
    shap_values_by_feature: dict[str, float]
    shap_additive_error: float
    top_drivers: tuple[ShapReasonDriver, ...]
    shap_reason_codes: dict[str, Any]
    explanation_en: str
    explanation_sw: str
    hitl_required: bool
    hitl_ticket: HITLReviewTicket | None


_REASON_TEMPLATES: dict[str, dict[str, tuple[str, str, str]]] = {
    # feature: { "RISK_INCREASING": (code, en, sw), "RISK_REDUCING": (code, en, sw) }
    "pos_scans_per_day": {
        "RISK_INCREASING": (
            "POS_VELOCITY_LOW",
            "Daily verified POS barcode scan velocity is below peer turnover benchmarks.",
            "Kasi ya mauzo yaliyothibitishwa kwenye POS kwa siku iko chini ya kiwango kinachohitajika.",
        ),
        "RISK_REDUCING": (
            "POS_VELOCITY_STRONG",
            "Consistent daily verified POS scan velocity supports working-capital turnover.",
            "Kasi imara ya mauzo yaliyothibitishwa kwenye POS inaunga mkono uwezo wa kurejesha mkopo wa stoo.",
        ),
    },
    "log1p_cogs_kes": {
        "RISK_INCREASING": (
            "COGS_VOLUME_NARROW",
            "Verified 14-day POS cost of goods sold (COGS) volume limits safe credit headroom.",
            "Kiwango cha mauzo ya bidhaa (COGS) kwa siku 14 zilizopita kinapunguza ukomo wa mkopo salama.",
        ),
        "RISK_REDUCING": (
            "COGS_VOLUME_HEALTHY",
            "Strong 14-day verified POS COGS turnover anchors higher inventory credit headroom.",
            "Mzunguko mzuri wa thamani ya bidhaa zilizouzwa (COGS) kwa siku 14 unaongeza ukomo wa mkopo.",
        ),
    },
    "active_pos_days_14d": {
        "RISK_INCREASING": (
            "TRADING_CONTINUITY_LOW",
            "Fewer active POS trading days in the past 14 days increase operational uncertainty.",
            "Siku chache za biashara kwenye POS katika siku 14 zilizopita zinaongeza hatari ya ucheleweshaji.",
        ),
        "RISK_REDUCING": (
            "TRADING_CONTINUITY_HIGH",
            "Steady 14-day shop opening continuity lowers repayment risk.",
            "Uthabiti wa kufungua duka na kutumia POS karibu kila siku unapunguza hatari ya mkopo.",
        ),
    },
    "stock_turn_consistency_bps": {
        "RISK_INCREASING": (
            "STOCK_TURN_VOLATILE",
            "Erratic week-over-week inventory turnover signals uneven cashflow predictability.",
            "Mabadiliko makubwa ya mzunguko wa stoo kutoka wiki hadi wiki yanapunguza uhakika wa mapato.",
        ),
        "RISK_REDUCING": (
            "STOCK_TURN_STABLE",
            "Steady stock-turn consistency demonstrates predictable daily shelf replenishment.",
            "Mzunguko thabiti wa stoo unaonyesha mahitaji ya wateja yaliyo na uhakika.",
        ),
    },
    "deni_recovery_rate_bps": {
        "RISK_INCREASING": (
            "DENI_RECOVERY_WEAK",
            "Digital deni customer tab recovery rate is below the 85% target threshold.",
            "Kiwango cha ukusanyaji wa madeni ya wateja (Digital Deni) kiko chini ya asilimia 85.",
        ),
        "RISK_REDUCING": (
            "DENI_RECOVERY_STRONG",
            "High Digital Deni collection discipline supports reliable daily M-PESA Ratiba sweeps.",
            "Ukusanyaji bora wa Digital Deni unahakikisha urejeshaji wa M-PESA Ratiba kila jioni.",
        ),
    },
    "deni_overdue_30d_bps": {
        "RISK_INCREASING": (
            "DENI_OVERDUE_ELEVATED",
            "Share of customer deni balances overdue beyond 30 days ties up working capital.",
            "Sehemu kubwa ya madeni ya wateja yaliyochelewa zaidi ya siku 30 inabana mtaji wa duka.",
        ),
        "RISK_REDUCING": (
            "DENI_OVERDUE_LOW",
            "Minimal 30-day overdue customer tabs keep shop liquidity healthy.",
            "Kiwango kidogo cha madeni ya wateja yaliyochelewa siku 30 kinalinda mtaji wa duka.",
        ),
    },
    "b2b_on_time_settlement_bps": {
        "RISK_INCREASING": (
            "B2B_SETTLEMENT_DELAYED",
            "Historical delays on closed-loop B2B restock settlements elevate default risk.",
            "Ucheleweshaji wa awali katika kulipa ankara za stoo (B2B) unaongeza alama ya hatari.",
        ),
        "RISK_REDUCING": (
            "B2B_SETTLEMENT_RELIABLE",
            "Strong record of on-time M-PESA B2B settlements lowers probability of default.",
            "Rekodi nzuri ya kulipa ankara za stoo (B2B) kwa wakati inapunguza uwezekano wa kushindwa kulipa.",
        ),
    },
    "stockout_events_14d": {
        "RISK_INCREASING": (
            "FREQUENT_STOCKOUTS",
            "Repeated core-SKU stockout interruptions over 14 days depress revenue capture.",
            "Kukwama mara kwa mara kwa stoo ya bidhaa muhimu katika siku 14 kunapunguza mauzo.",
        ),
        "RISK_REDUCING": (
            "STOCK_AVAILABILITY_HIGH",
            "Low stockout incidence preserves consistent customer basket conversion.",
            "Upatikanaji mzuri wa bidhaa dukani bila kukwama stoo unalinda mapato ya kila siku.",
        ),
    },
    "unreconciled_till_anomalies_14d": {
        "RISK_INCREASING": (
            "SHRINKAGE_ANOMALY_FLAG",
            "Unreconciled till-to-shelf variance requires verification prior to expanding credit.",
            "Kuna matukio ya upotevu wa stoo/keshia ambayo hayajasuluhishwa na yanahitaji uhakiki.",
        ),
        "RISK_REDUCING": (
            "TILL_RECONCILED_CLEAN",
            "Clean POS-to-till reconciliation supports full inventory credit eligibility.",
            "Ulinganifu safi wa POS na droo ya pesa unaongeza uaminifu wa ukopeshaji wa stoo.",
        ),
    },
}


def application_to_feature_vector(app: UnderwritingApplication) -> np.ndarray:
    """Convert strict commercial application metrics into the numeric feature vector."""
    pos_scans_per_day = float(app.pos_scan_count_14d) / 14.0
    cogs_kes = float(app.verified_14d_cogs_cents // 100)
    log1p_cogs_kes = math.log1p(max(0.0, cogs_kes))
    return np.asarray(
        [
            pos_scans_per_day,
            log1p_cogs_kes,
            float(app.active_pos_days_14d),
            float(app.stock_turn_consistency_bps),
            float(app.deni_recovery_rate_bps),
            float(app.deni_overdue_30d_bps),
            float(app.b2b_on_time_settlement_bps),
            float(app.stockout_events_14d),
            float(app.unreconciled_till_anomalies_14d),
        ],
        dtype=np.float64,
    )


def generate_duka_credit_portfolio(seed: int = 202612, n_samples: int = 900) -> tuple[np.ndarray, np.ndarray]:
    """Generate realistic calibrated Zimmerman Ward POS credit portfolio with monotonic risk."""
    rng = np.random.default_rng(seed)
    pos_scans = rng.uniform(4.0, 95.0, size=n_samples)
    cogs_kes = rng.uniform(15_000.0, 420_000.0, size=n_samples)
    log_cogs = np.log1p(cogs_kes)
    active_days = rng.integers(5, 15, size=n_samples).astype(np.float64)
    stock_turn = rng.uniform(3_000.0, 9_800.0, size=n_samples)
    deni_rec = rng.uniform(4_500.0, 9_950.0, size=n_samples)
    deni_ovd = rng.uniform(0.0, 4_500.0, size=n_samples)
    b2b_ontime = rng.uniform(5_000.0, 10_000.0, size=n_samples)
    stockouts = rng.integers(0, 7, size=n_samples).astype(np.float64)
    anomalies = rng.choice([0.0, 1.0, 2.0, 3.0], size=n_samples, p=[0.78, 0.13, 0.06, 0.03])

    x_mat = np.column_stack(
        [
            pos_scans,
            log_cogs,
            active_days,
            stock_turn,
            deni_rec,
            deni_ovd,
            b2b_ontime,
            stockouts,
            anomalies,
        ]
    )

    # True monotonic log-odds surface aligned with Kenyan inventory lending risk
    logit = (
        2.35
        - 0.030 * pos_scans
        - 0.28 * (log_cogs - 10.5)
        - 0.18 * (active_days - 10.0)
        - 0.00028 * (stock_turn - 6_500.0)
        - 0.00045 * (deni_rec - 7_500.0)
        + 0.00050 * deni_ovd
        - 0.00042 * (b2b_ontime - 8_000.0)
        + 0.24 * stockouts
        + 0.72 * anomalies
    )
    prob = 1.0 / (1.0 + np.exp(-logit))
    y = rng.binomial(1, prob).astype(np.int64)
    return x_mat, y


class MonotonicCreditScorecard:
    """Monotonic GBDT credit scorer with exact TreeSHAP & ODPC Section 35 HITL workflow."""

    def __init__(
        self,
        *,
        hitl_queue: HITLComplianceQueue | None = None,
        random_state: int = 202612,
    ) -> None:
        self.random_state = random_state
        self.hitl_queue = hitl_queue if hitl_queue is not None else HITLComplianceQueue()
        self._fitted = False
        self._model: lgb.LGBMClassifier | None = None
        self._explainer: shap.TreeExplainer | None = None
        self._base_log_odds: float = 0.0

    def fit(self, x_mat: np.ndarray, y: np.ndarray) -> "MonotonicCreditScorecard":
        if x_mat.ndim != 2 or x_mat.shape[1] != len(FEATURE_NAMES):
            raise ValueError(f"Expected feature matrix shape (N, {len(FEATURE_NAMES)})")
        if len(np.unique(y)) < 2:
            raise ValueError("Training targets must include both default and non-default classes")

        self._model = lgb.LGBMClassifier(
            n_estimators=90,
            learning_rate=0.05,
            num_leaves=15,
            min_child_samples=20,
            monotone_constraints=list(MONOTONE_CONSTRAINTS),
            monotone_constraints_method="advanced",
            random_state=self.random_state,
            n_jobs=1,
            verbose=-1,
        )
        self._model.fit(x_mat, y)
        self._explainer = shap.TreeExplainer(
            self._model.booster_,
            feature_perturbation="tree_path_dependent",
            model_output="raw",
        )
        exp_val = self._explainer.expected_value
        if isinstance(exp_val, (list, tuple, np.ndarray)):
            arr = np.asarray(exp_val, dtype=np.float64).ravel()
            self._base_log_odds = float(arr[-1])
        else:
            self._base_log_odds = float(exp_val)
        self._fitted = True
        return self

    @classmethod
    def train_default(
        cls,
        *,
        hitl_queue: HITLComplianceQueue | None = None,
        seed: int = 202612,
    ) -> "MonotonicCreditScorecard":
        x_mat, y = generate_duka_credit_portfolio(seed=seed)
        return cls(hitl_queue=hitl_queue, random_state=seed).fit(x_mat, y)

    def predict_pd(self, app: UnderwritingApplication) -> float:
        if not self._fitted or self._model is None:
            raise RuntimeError("MonotonicCreditScorecard must be fitted first")
        x = application_to_feature_vector(app).reshape(1, -1)
        return float(self._model.predict_proba(x)[0, 1])

    def evaluate(
        self,
        app: UnderwritingApplication,
        *,
        now_epoch_s: int | None = None,
    ) -> CreditDecisionResult:
        if not self._fitted or self._model is None or self._explainer is None:
            raise RuntimeError("MonotonicCreditScorecard must be fitted before evaluate()")

        x = application_to_feature_vector(app).reshape(1, -1)
        raw_margin = float(self._model.predict(x, raw_score=True)[0])
        predicted_pd = 1.0 / (1.0 + math.exp(-raw_margin))

        shap_out = self._explainer.shap_values(x)
        if isinstance(shap_out, list):
            phi_vec = np.asarray(shap_out[-1], dtype=np.float64).reshape(-1)
        else:
            arr = np.asarray(shap_out, dtype=np.float64)
            if arr.ndim == 3:
                phi_vec = arr[0, :, -1]
            else:
                phi_vec = arr.reshape(-1)

        if phi_vec.shape[0] != len(FEATURE_NAMES):
            raise RuntimeError(
                f"TreeSHAP vector length mismatch: {phi_vec.shape[0]} != {len(FEATURE_NAMES)}"
            )

        reconstructed_margin = self._base_log_odds + float(np.sum(phi_vec))
        additive_error = abs(reconstructed_margin - raw_margin)

        shap_by_feature = {
            fname: float(phi) for fname, phi in zip(FEATURE_NAMES, phi_vec)
        }

        drivers: list[ShapReasonDriver] = []
        for idx, fname in enumerate(FEATURE_NAMES):
            phi = float(phi_vec[idx])
            direction = "RISK_INCREASING" if phi >= 0.0 else "RISK_REDUCING"
            code, msg_en, msg_sw = _REASON_TEMPLATES[fname][direction]
            drivers.append(
                ShapReasonDriver(
                    feature=fname,
                    code=code,
                    direction=direction,
                    shap_log_odds=phi,
                    feature_value=float(x[0, idx]),
                    reason_en=msg_en,
                    reason_sw=msg_sw,
                )
            )
        drivers.sort(key=lambda d: abs(d.shap_log_odds), reverse=True)
        top_drivers = tuple(drivers[:4])

        # Determine closed-loop ceiling strictly within 40% - 50% (4000 - 5000 bps) of verified 14d COGS
        if predicted_pd <= 0.05:
            cap_bps = CREDIT_MAX_CAP_BPS  # 5000 bps = 50%
        elif predicted_pd <= 0.12:
            cap_bps = 4_500  # 45%
        else:
            cap_bps = CREDIT_MIN_CAP_BPS  # 4000 bps = 40%

        credit_ceiling_cents = bps_of_cents_floor(app.verified_14d_cogs_cents, cap_bps)
        require_kes_cents(credit_ceiling_cents, "credit_ceiling_cents")

        # Decision thresholds + HITL gating
        if predicted_pd > 0.22:
            outcome = DecisionOutcome.ADVERSE_DECLINED
            approved_cents = 0
            hitl_required = True
        elif predicted_pd > 0.12 or app.unreconciled_till_anomalies_14d > 0:
            outcome = DecisionOutcome.BORDERLINE_REVIEW
            approved_cents = min(app.requested_principal_cents, credit_ceiling_cents)
            hitl_required = True
        elif app.requested_principal_cents > credit_ceiling_cents:
            outcome = DecisionOutcome.APPROVED_CAPPED
            approved_cents = credit_ceiling_cents
            hitl_required = True
        else:
            outcome = DecisionOutcome.APPROVED
            approved_cents = app.requested_principal_cents
            hitl_required = False

        require_kes_cents(approved_cents, "approved_principal_cents")

        explanation_en, explanation_sw = _build_bilingual_summary(
            outcome=outcome,
            predicted_pd=predicted_pd,
            approved_cents=approved_cents,
            ceiling_cents=credit_ceiling_cents,
            cap_bps=cap_bps,
            top_drivers=top_drivers,
        )

        shap_reason_codes: dict[str, Any] = {
            "version": "odpc-sec35-v1",
            "disbursement_mode": "CLOSED_LOOP_PRODUCER_B2B_ONLY",
            "cash_disbursement_cents": 0,
            "outcome": outcome.value,
            "predicted_pd": round(predicted_pd, 6),
            "base_log_odds": round(self._base_log_odds, 6),
            "predicted_log_odds": round(raw_margin, 6),
            "shap_additive_error": additive_error,
            "verified_14d_cogs_cents": app.verified_14d_cogs_cents,
            "cap_bps": cap_bps,
            "credit_ceiling_cents": credit_ceiling_cents,
            "approved_principal_cents": approved_cents,
            "prohibited_features_checked": True,
            "top_factors": [
                {
                    "feature": d.feature,
                    "code": d.code,
                    "direction": d.direction,
                    "shap_log_odds": round(d.shap_log_odds, 6),
                    "reason_en": d.reason_en,
                    "reason_sw": d.reason_sw,
                }
                for d in top_drivers
            ],
        }

        ticket: HITLReviewTicket | None = None
        if hitl_required:
            ticket = self.hitl_queue.enqueue(
                duka_id=app.duka_id,
                linked_b2b_order_id=app.linked_b2b_order_id,
                decision_outcome=outcome.value,
                recommended_principal_cents=approved_cents,
                verified_14d_cogs_cents=app.verified_14d_cogs_cents,
                predicted_pd=predicted_pd,
                shap_reason_codes=shap_reason_codes,
                explanation_en=explanation_en,
                explanation_sw=explanation_sw,
                now_epoch_s=now_epoch_s,
            )

        return CreditDecisionResult(
            duka_id=app.duka_id,
            linked_b2b_order_id=app.linked_b2b_order_id,
            outcome=outcome,
            disbursement_mode="CLOSED_LOOP_PRODUCER_B2B_ONLY",
            cash_disbursement_cents=0,
            verified_14d_cogs_cents=app.verified_14d_cogs_cents,
            cap_bps=cap_bps,
            credit_ceiling_cents=credit_ceiling_cents,
            approved_principal_cents=approved_cents,
            predicted_pd=predicted_pd,
            base_log_odds=self._base_log_odds,
            predicted_log_odds=raw_margin,
            shap_values_by_feature=shap_by_feature,
            shap_additive_error=additive_error,
            top_drivers=top_drivers,
            shap_reason_codes=shap_reason_codes,
            explanation_en=explanation_en,
            explanation_sw=explanation_sw,
            hitl_required=hitl_required,
            hitl_ticket=ticket,
        )


def _build_bilingual_summary(
    *,
    outcome: DecisionOutcome,
    predicted_pd: float,
    approved_cents: int,
    ceiling_cents: int,
    cap_bps: int,
    top_drivers: Sequence[ShapReasonDriver],
) -> tuple[str, str]:
    cap_pct = f"{cap_bps // 100}.{cap_bps % 100:02d}%"
    approved_str = format_kes_cents(approved_cents)
    ceiling_str = format_kes_cents(ceiling_cents)
    lead = top_drivers[0] if top_drivers else None
    second = top_drivers[1] if len(top_drivers) > 1 else None

    if outcome == DecisionOutcome.APPROVED:
        en_head = (
            f"Approved closed-loop B2B inventory restock credit of {approved_str} "
            f"(ceiling {ceiling_str} at {cap_pct} of verified 14-day POS COGS; 0 KES cash payout)."
        )
        sw_head = (
            f"Mkopo wa stoo wa B2B wa {approved_str} umeidhinishwa (ukomo {ceiling_str}, "
            f"{cap_pct} ya COGS ya siku 14; hakuna pesa taslimu zinazotolewa mkononi)."
        )
    elif outcome == DecisionOutcome.APPROVED_CAPPED:
        en_head = (
            f"Requested restock amount exceeds policy ceiling; capped limit is {approved_str} "
            f"({cap_pct} of 14-day POS COGS) queued for 24-hour human review."
        )
        sw_head = (
            f"Kiasi kilichoombwa kimezidi ukomo wa siku 14 ({cap_pct} ya COGS); kiasi "
            f"kilichopendekezwa ni {approved_str} na kimetumwa kwa uhakiki wa saa 24."
        )
    elif outcome == DecisionOutcome.BORDERLINE_REVIEW:
        en_head = (
            f"Borderline risk score (PD={predicted_pd:.1%}) queued for mandatory 24-hour human "
            f"underwriter review; ceiling {ceiling_str}."
        )
        sw_head = (
            f"Alama ya hatari iko katikati (PD={predicted_pd:.1%}); ombi limepelekwa kwa mhakiki "
            f"ndani ya saa 24 (ukomo {ceiling_str})."
        )
    else:
        en_head = (
            f"Closed-loop inventory credit declined (PD={predicted_pd:.1%}) and routed for "
            f"24-hour human review under ODPC Section 35; you may submit supporting shop context."
        )
        sw_head = (
            f"Ombi la mkopo wa stoo limekataliwa kwa sasa (PD={predicted_pd:.1%}) na limepelekwa "
            f"kwa uhakiki wa saa 24 chini ya Kifungu cha 35 cha ODPC; unaweza kuwasilisha maelezo ya ziada."
        )

    factors_en = " ".join(f"[{d.code}] {d.reason_en}" for d in (lead, second) if d is not None)
    factors_sw = " ".join(f"[{d.code}] {d.reason_sw}" for d in (lead, second) if d is not None)
    return f"{en_head} Primary drivers: {factors_en}".strip(), f"{sw_head} Sababu kuu: {factors_sw}".strip()
