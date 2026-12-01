"""Stochastic Inventory & Kadogo Demand Forecaster (LightGBM + Croston/SBA).

Outputs exact 48h/72h discrete stockout probability distributions, dynamic
safety stock levels, and integer-cent draft B2B restock carts with Parent-Child
kadogo pack deconsolidation math. Zero floating-point currency is permitted.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
from typing import Iterable, Sequence

import lightgbm as lgb
import numpy as np
from scipy.stats import nbinom, poisson

from ml.common.money import require_kes_cents
from ml.demand_forecasting.croston_sba import (
    IntermittentPattern,
    croston_forecast,
    sba_forecast,
)

FEATURE_NAMES: tuple[str, ...] = (
    "croston_rate",
    "sba_rate",
    "nonzero_size_mean",
    "expected_interval_days",
    "adi",
    "cv_squared",
    "overdispersion",
    "zero_fraction",
    "mean_7d",
    "mean_14d",
    "std_14d",
    "max_14d",
    "last_1d",
    "is_end_of_month",
    "is_kadogo_fractional",
    "gross_margin_bps",
)


@dataclass(frozen=True)
class SkuInventoryState:
    duka_id: str
    sku_id: str
    sku_name: str
    on_hand_base_units: int
    reserved_b2c_base_units: int
    wholesale_pack_cents: int
    unit_cogs_cents: int
    retail_price_cents: int
    daily_sales_base_units: tuple[int, ...]
    parent_sku_id: str | None = None
    conversion_factor: int = 1
    is_kadogo_fractional: bool = False
    lead_time_hours: int = 24
    is_end_of_month_window: bool = False
    days_to_expiry_earliest_batch: int = 90

    def __post_init__(self) -> None:
        if not self.duka_id or not self.sku_id:
            raise ValueError("duka_id and sku_id must be non-empty")
        if self.on_hand_base_units < 0 or self.reserved_b2c_base_units < 0:
            raise ValueError("Inventory unit counts must be non-negative")
        if self.reserved_b2c_base_units > self.on_hand_base_units:
            raise ValueError("reserved_b2c_base_units cannot exceed on_hand_base_units")
        if self.conversion_factor <= 0:
            raise ValueError("conversion_factor must be >= 1")
        if self.lead_time_hours <= 0:
            raise ValueError("lead_time_hours must be >= 1")
        require_kes_cents(self.wholesale_pack_cents, "wholesale_pack_cents")
        require_kes_cents(self.unit_cogs_cents, "unit_cogs_cents")
        require_kes_cents(self.retail_price_cents, "retail_price_cents")
        if not self.daily_sales_base_units:
            raise ValueError("daily_sales_base_units must contain historical observations")
        if any(x < 0 for x in self.daily_sales_base_units):
            raise ValueError("daily_sales_base_units cannot contain negative counts")

    @property
    def net_available_base_units(self) -> int:
        return self.on_hand_base_units - self.reserved_b2c_base_units


@dataclass(frozen=True)
class TrainingSample:
    state: SkuInventoryState
    target_48h_units: int
    target_72h_units: int


@dataclass(frozen=True)
class StockoutDistribution:
    horizon_hours: int
    mean_demand_units: float
    std_demand_units: float
    stockout_probability: float
    expected_shortfall_units: float
    p10_units: int
    p50_units: int
    p90_units: int
    p95_units: int
    pmf_tail_truncated_mass: float
    unit_probabilities: tuple[tuple[int, float], ...]


@dataclass(frozen=True)
class DraftRestockLineItem:
    sku_id: str
    order_sku_id: str
    sku_name: str
    demand_pattern: IntermittentPattern
    is_kadogo_fractional: bool
    conversion_factor: int
    needed_base_units: int
    recommended_packs: int
    unit_pack_cents: int
    line_total_cents: int
    safety_stock_base_units: int
    reorder_point_units: int
    stockout_prob_48h: float
    stockout_prob_72h: float

    def __post_init__(self) -> None:
        require_kes_cents(self.unit_pack_cents, "unit_pack_cents")
        require_kes_cents(self.line_total_cents, "line_total_cents")
        if self.line_total_cents != self.recommended_packs * self.unit_pack_cents:
            raise ValueError("Exact integer line total mismatch")


@dataclass(frozen=True)
class SkuForecastResult:
    sku_id: str
    demand_pattern: IntermittentPattern
    croston_daily_rate: float
    sba_daily_rate: float
    lgbm_48h_point: float
    lgbm_72h_point: float
    dist_48h: StockoutDistribution
    dist_72h: StockoutDistribution
    safety_stock_base_units: int
    reorder_point_units: int
    restock_recommended: bool
    draft_line_item: DraftRestockLineItem | None


@dataclass(frozen=True)
class DraftRestockCart:
    duka_id: str
    items: tuple[DraftRestockLineItem, ...]
    subtotal_cents: int
    total_recommended_packs: int

    def __post_init__(self) -> None:
        require_kes_cents(self.subtotal_cents, "subtotal_cents")
        if sum(i.line_total_cents for i in self.items) != self.subtotal_cents:
            raise ValueError("Cart subtotal_cents must equal exact sum of line_total_cents")


def extract_demand_features(state: SkuInventoryState) -> np.ndarray:
    """Build deterministic ML + Croston/SBA feature vector for a SKU window."""
    series = [float(x) for x in state.daily_sales_base_units]
    c_est = croston_forecast(series)
    s_est = sba_forecast(series)

    arr = np.asarray(series, dtype=np.float64)
    w7 = arr[-7:] if arr.size >= 7 else arr
    w14 = arr[-14:] if arr.size >= 14 else arr
    zero_frac = float(np.mean(arr == 0.0))

    if state.retail_price_cents > 0:
        margin_bps = float(
            ((state.retail_price_cents - state.unit_cogs_cents) * 10_000)
            // state.retail_price_cents
        )
    else:
        margin_bps = 0.0

    return np.asarray(
        [
            c_est.demand_rate_per_day,
            s_est.demand_rate_per_day,
            s_est.expected_nonzero_size,
            s_est.expected_interval_days,
            s_est.adi,
            s_est.size_cv_squared,
            s_est.overdispersion_factor,
            zero_frac,
            float(np.mean(w7)),
            float(np.mean(w14)),
            float(np.std(w14)),
            float(np.max(w14)),
            float(arr[-1]),
            1.0 if state.is_end_of_month_window else 0.0,
            1.0 if state.is_kadogo_fractional else 0.0,
            margin_bps,
        ],
        dtype=np.float64,
    )


def _moment_matched_pmf(mean_units: float, variance_units: float) -> tuple[np.ndarray, float, float, float]:
    """Build moment-matched Poisson/NegBin PMF array and remaining tail mass."""
    mu = max(1e-6, float(mean_units))
    var = max(mu, float(variance_units))

    if var <= mu * 1.02:
        rv = poisson(mu)
    else:
        # Moment-matched NegBin: mu = r*(1-p)/p, var = r*(1-p)/p^2 => p = mu/var, r = mu*p/(1-p)
        p = min(0.9999, max(1e-4, mu / var))
        r = max(0.05, mu * p / (1.0 - p))
        rv = nbinom(r, p)

    p999 = int(max(10, min(4000, math.ceil(float(rv.ppf(0.9995))))))
    k_grid = np.arange(0, p999 + 1, dtype=np.int64)
    pmf = np.maximum(rv.pmf(k_grid), 0.0)
    tail_mass = max(0.0, 1.0 - float(np.sum(pmf)))
    return pmf, tail_mass, mu, var


def _summarize_pmf(
    horizon_hours: int,
    pmf: np.ndarray,
    tail_mass: float,
    mean_units: float,
    variance_units: float,
    net_available: int,
) -> StockoutDistribution:
    """Compute quantiles, stockout probability, and expected shortfall from a discrete PMF."""
    k_grid = np.arange(0, pmf.size, dtype=np.int64)
    max_k = int(pmf.size - 1)
    if net_available < max_k:
        stockout_prob = float(np.sum(pmf[net_available + 1 :])) + tail_mass
        shortfall_grid = k_grid[net_available + 1 :] - net_available
        expected_shortfall = float(np.sum(shortfall_grid * pmf[net_available + 1 :]))
    else:
        stockout_prob = tail_mass
        expected_shortfall = 0.0
    stockout_prob = min(1.0, max(0.0, stockout_prob))

    cdf = np.cumsum(pmf)

    def quantile_u(q: float) -> int:
        idx = int(np.searchsorted(cdf, q, side="left"))
        return int(min(idx, max_k))

    probs = tuple((int(k), float(p)) for k, p in zip(k_grid, pmf) if p >= 1e-6)
    return StockoutDistribution(
        horizon_hours=horizon_hours,
        mean_demand_units=float(mean_units),
        std_demand_units=math.sqrt(max(float(mean_units), float(variance_units))),
        stockout_probability=stockout_prob,
        expected_shortfall_units=expected_shortfall,
        p10_units=quantile_u(0.10),
        p50_units=quantile_u(0.50),
        p90_units=quantile_u(0.90),
        p95_units=quantile_u(0.95),
        pmf_tail_truncated_mass=float(tail_mass),
        unit_probabilities=probs,
    )


def _discrete_horizon_distribution(
    horizon_hours: int,
    mean_units: float,
    variance_units: float,
    net_available: int,
) -> StockoutDistribution:
    """Construct exact discrete PMF via Poisson or Negative Binomial moment-matching."""
    pmf, tail_mass, mu, var = _moment_matched_pmf(mean_units, variance_units)
    return _summarize_pmf(horizon_hours, pmf, tail_mass, mu, var, net_available)


def generate_zimmerman_sku_history(seed: int = 202612, n_skus: int = 160) -> list[TrainingSample]:
    """Generate deterministic Zimmerman Ward synthetic calibration dataset (smooth to lumpy)."""
    rng = np.random.default_rng(seed)
    samples: list[TrainingSample] = []
    history_days = 42

    for idx in range(n_skus):
        regime = idx % 4  # 0: smooth staple, 1: erratic soda/snack, 2: intermittent oil, 3: lumpy kadogo
        is_kadogo = regime in (2, 3)
        eom = bool(rng.integers(0, 4) == 0)
        eom_mult = 1.25 if eom else 1.0

        series_all: list[int] = []
        if regime == 0:  # Smooth daily maize meal / milk
            lam = float(rng.uniform(4.5, 16.0)) * eom_mult
            draws = rng.poisson(lam, size=history_days + 3)
            series_all = [int(x) for x in draws]
            conv = 12
            pack_cents = 168_000  # KES 1,680.00 bale
            cogs_cents = 14_000
            retail_cents = 17_000
        elif regime == 1:  # Erratic weekend/sunny beverage
            for d in range(history_days + 3):
                weekend = 1.6 if (d % 7) in (4, 5, 6) else 0.7
                qty = int(rng.negative_binomial(3, 3.0 / (3.0 + 4.0 * weekend * eom_mult)))
                series_all.append(qty)
            conv = 24
            pack_cents = 120_000
            cogs_cents = 5_000
            retail_cents = 6_500
        elif regime == 2:  # Intermittent wholesale / small oil pouches
            p_hit = float(rng.uniform(0.28, 0.48))
            for _ in range(history_days + 3):
                if rng.random() < p_hit:
                    series_all.append(int(rng.integers(1, 5)))
                else:
                    series_all.append(0)
            conv = 20
            pack_cents = 310_000
            cogs_cents = 15_500
            retail_cents = 19_000
        else:  # Lumpy kadogo loose scoops (KES 10/20/50 sugar / detergent)
            p_hit = float(rng.uniform(0.18, 0.36))
            for _ in range(history_days + 3):
                if rng.random() < p_hit:
                    cluster = int(rng.negative_binomial(2, 0.25)) + 3
                    series_all.append(cluster)
                else:
                    series_all.append(0)
            conv = 100
            pack_cents = 650_000
            cogs_cents = 6_500
            retail_cents = 8_000

        state = SkuInventoryState(
            duka_id=f"duka-zim-{(idx % 30) + 1:03d}",
            sku_id=f"sku-zim-{idx + 1:04d}",
            sku_name=f"Zimbabwe/Zimmerman SKU {idx + 1}",
            parent_sku_id=f"parent-bulk-{idx + 1:04d}" if conv > 1 else None,
            conversion_factor=conv,
            is_kadogo_fractional=is_kadogo,
            on_hand_base_units=int(rng.integers(4, 40)),
            reserved_b2c_base_units=0,
            lead_time_hours=24,
            wholesale_pack_cents=pack_cents,
            unit_cogs_cents=cogs_cents,
            retail_price_cents=retail_cents,
            daily_sales_base_units=tuple(series_all[:history_days]),
            is_end_of_month_window=eom,
        )
        samples.append(
            TrainingSample(
                state=state,
                target_48h_units=sum(series_all[history_days : history_days + 2]),
                target_72h_units=sum(series_all[history_days : history_days + 3]),
            )
        )
    return samples


class StochasticKadogoForecaster:
    """Combines LightGBM quantile + Tweedie/Poisson models with Croston/SBA estimators."""

    def __init__(self, random_state: int = 42) -> None:
        self.random_state = random_state
        self._fitted = False
        self._model_48h_mean: lgb.LGBMRegressor | None = None
        self._model_48h_p90: lgb.LGBMRegressor | None = None
        self._model_72h_mean: lgb.LGBMRegressor | None = None
        self._model_72h_p90: lgb.LGBMRegressor | None = None

    def fit(self, samples: Sequence[TrainingSample]) -> "StochasticKadogoForecaster":
        if len(samples) < 20:
            raise ValueError("Need at least 20 training samples to fit LightGBM forecaster")

        x_mat = np.vstack([extract_demand_features(s.state) for s in samples])
        y_48 = np.asarray([float(s.target_48h_units) for s in samples], dtype=np.float64)
        y_72 = np.asarray([float(s.target_72h_units) for s in samples], dtype=np.float64)

        common_params = dict(
            n_estimators=80,
            learning_rate=0.06,
            num_leaves=15,
            min_child_samples=8,
            subsample=0.9,
            colsample_bytree=0.9,
            random_state=self.random_state,
            n_jobs=1,
            verbose=-1,
        )

        self._model_48h_mean = lgb.LGBMRegressor(
            objective="tweedie", tweedie_variance_power=1.35, **common_params
        )
        self._model_48h_p90 = lgb.LGBMRegressor(
            objective="quantile", alpha=0.90, **common_params
        )
        self._model_72h_mean = lgb.LGBMRegressor(
            objective="tweedie", tweedie_variance_power=1.35, **common_params
        )
        self._model_72h_p90 = lgb.LGBMRegressor(
            objective="quantile", alpha=0.90, **common_params
        )

        self._model_48h_mean.fit(x_mat, y_48)
        self._model_48h_p90.fit(x_mat, y_48)
        self._model_72h_mean.fit(x_mat, y_72)
        self._model_72h_p90.fit(x_mat, y_72)
        self._fitted = True
        return self

    @classmethod
    def train_default(cls, seed: int = 202612) -> "StochasticKadogoForecaster":
        samples = generate_zimmerman_sku_history(seed=seed)
        return cls(random_state=seed).fit(samples)

    def predict_sku(
        self,
        state: SkuInventoryState,
        service_level: float = 0.95,
        stockout_trigger_prob: float = 0.20,
    ) -> SkuForecastResult:
        if not self._fitted or self._model_48h_mean is None or self._model_72h_mean is None:
            raise RuntimeError("Forecaster must be fitted before predict_sku()")
        if not (0.5 < service_level < 0.999):
            raise ValueError("service_level must be in (0.5, 0.999)")

        x = extract_demand_features(state).reshape(1, -1)
        c_est = croston_forecast(state.daily_sales_base_units)
        s_est = sba_forecast(state.daily_sales_base_units)

        lgb_48 = max(0.0, float(self._model_48h_mean.predict(x)[0]))
        lgb_48_p90 = max(lgb_48, float(self._model_48h_p90.predict(x)[0]))  # type: ignore[union-attr]
        lgb_72 = max(0.0, float(self._model_72h_mean.predict(x)[0]))
        lgb_72_p90 = max(lgb_72, float(self._model_72h_p90.predict(x)[0]))  # type: ignore[union-attr]

        # Blend SBA intermittent prior heavily on intermittent/lumpy SKUs
        sba_weight = (
            0.45
            if s_est.pattern in (IntermittentPattern.INTERMITTENT, IntermittentPattern.LUMPY)
            else 0.15
        )
        mean_48 = (1.0 - sba_weight) * lgb_48 + sba_weight * (s_est.demand_rate_per_day * 2.0)
        mean_72 = max(
            mean_48,
            (1.0 - sba_weight) * lgb_72 + sba_weight * (s_est.demand_rate_per_day * 3.0),
        )

        # Calibrate variance from quantile spread (Gaussian approx q90 - mu = 1.2816 * sigma) & SBA overdispersion
        sigma_q48 = max(0.0, (lgb_48_p90 - lgb_48) / 1.2816)
        sigma_q72 = max(0.0, (lgb_72_p90 - lgb_72) / 1.2816)
        var_48 = max(mean_48 * s_est.overdispersion_factor, sigma_q48 ** 2, mean_48)
        var_72 = max(mean_72 * s_est.overdispersion_factor, sigma_q72 ** 2, mean_72)

        net_avail = state.net_available_base_units
        pmf_48, tail_48, mu_48_eff, var_48_eff = _moment_matched_pmf(mean_48, var_48)
        dist_48 = _summarize_pmf(48, pmf_48, tail_48, mu_48_eff, var_48_eff, net_avail)

        # Enforce exact stochastic dominance on 72h = D_48h + D_inc24h via discrete convolution
        inc_mean = max(s_est.demand_rate_per_day * 0.5, mean_72 - mean_48, 0.05)
        inc_var = max(inc_mean * s_est.overdispersion_factor, var_72 - var_48, inc_mean)
        pmf_inc, tail_inc, mu_inc_eff, var_inc_eff = _moment_matched_pmf(inc_mean, inc_var)
        pmf_72_full = np.convolve(pmf_48, pmf_inc)
        pmf_72 = pmf_72_full[:5000]
        truncated_conv = float(np.sum(pmf_72_full[5000:]))
        tail_72 = max(0.0, 1.0 - float(np.sum(pmf_72)) + truncated_conv * 0.0)
        dist_72 = _summarize_pmf(
            72,
            pmf_72,
            tail_72,
            mu_48_eff + mu_inc_eff,
            var_48_eff + var_inc_eff,
            net_avail,
        )

        # Dynamic safety stock over lead time + 48h review cycle
        review_plus_lt_days = (float(state.lead_time_hours) + 48.0) / 24.0
        daily_mean = max(1e-6, mean_72 / 3.0)
        lt_mean = daily_mean * review_plus_lt_days
        lt_var = max(lt_mean, (var_72 / 3.0) * review_plus_lt_days)
        lt_dist = _discrete_horizon_distribution(
            state.lead_time_hours + 48, lt_mean, lt_var, net_avail
        )
        service_target = lt_dist.p95_units if service_level >= 0.94 else lt_dist.p90_units
        safety_stock = max(0, service_target - int(round(lt_mean)))
        reorder_point = max(1, int(math.ceil(daily_mean * (state.lead_time_hours / 24.0))) + safety_stock)

        restock_needed = (
            net_avail < reorder_point
            or dist_48.stockout_probability >= stockout_trigger_prob
            or dist_72.stockout_probability >= (stockout_trigger_prob + 0.10)
        )

        draft_item: DraftRestockLineItem | None = None
        if restock_needed:
            target_cover_units = dist_72.p90_units + safety_stock
            needed_units = max(1, target_cover_units - net_avail)
            packs = int(math.ceil(needed_units / float(state.conversion_factor)))
            packs = max(1, packs)
            order_sku = state.parent_sku_id if state.parent_sku_id else state.sku_id
            line_total_cents = packs * state.wholesale_pack_cents
            draft_item = DraftRestockLineItem(
                sku_id=state.sku_id,
                order_sku_id=order_sku,
                sku_name=state.sku_name,
                demand_pattern=s_est.pattern,
                is_kadogo_fractional=state.is_kadogo_fractional,
                conversion_factor=state.conversion_factor,
                needed_base_units=needed_units,
                recommended_packs=packs,
                unit_pack_cents=state.wholesale_pack_cents,
                line_total_cents=line_total_cents,
                safety_stock_base_units=safety_stock,
                reorder_point_units=reorder_point,
                stockout_prob_48h=dist_48.stockout_probability,
                stockout_prob_72h=dist_72.stockout_probability,
            )

        return SkuForecastResult(
            sku_id=state.sku_id,
            demand_pattern=s_est.pattern,
            croston_daily_rate=c_est.demand_rate_per_day,
            sba_daily_rate=s_est.demand_rate_per_day,
            lgbm_48h_point=lgb_48,
            lgbm_72h_point=lgb_72,
            dist_48h=dist_48,
            dist_72h=dist_72,
            safety_stock_base_units=safety_stock,
            reorder_point_units=reorder_point,
            restock_recommended=restock_needed,
            draft_line_item=draft_item,
        )

    def build_draft_restock_cart(
        self,
        duka_id: str,
        sku_states: Iterable[SkuInventoryState],
        service_level: float = 0.95,
        stockout_trigger_prob: float = 0.20,
    ) -> DraftRestockCart:
        """Auto-populate draft B2B restock cart aggregating shared parent bulk SKUs cleanly."""
        merged_by_order_sku: dict[str, DraftRestockLineItem] = {}
        for st in sku_states:
            if st.duka_id != duka_id:
                raise ValueError(f"Mismatched duka_id {st.duka_id} != {duka_id}")
            res = self.predict_sku(
                st,
                service_level=service_level,
                stockout_trigger_prob=stockout_trigger_prob,
            )
            if res.draft_line_item is None:
                continue
            item = res.draft_line_item
            existing = merged_by_order_sku.get(item.order_sku_id)
            if existing is None:
                merged_by_order_sku[item.order_sku_id] = item
            else:
                # Multiple kadogo child SKUs sharing one bulk parent sack/jerrycan combine packs
                combined_needed = existing.needed_base_units + item.needed_base_units
                combined_packs = int(
                    math.ceil(combined_needed / float(existing.conversion_factor))
                )
                merged_by_order_sku[item.order_sku_id] = DraftRestockLineItem(
                    sku_id=existing.sku_id,
                    order_sku_id=existing.order_sku_id,
                    sku_name=existing.sku_name,
                    demand_pattern=existing.demand_pattern,
                    is_kadogo_fractional=existing.is_kadogo_fractional or item.is_kadogo_fractional,
                    conversion_factor=existing.conversion_factor,
                    needed_base_units=combined_needed,
                    recommended_packs=combined_packs,
                    unit_pack_cents=existing.unit_pack_cents,
                    line_total_cents=combined_packs * existing.unit_pack_cents,
                    safety_stock_base_units=max(
                        existing.safety_stock_base_units, item.safety_stock_base_units
                    ),
                    reorder_point_units=max(existing.reorder_point_units, item.reorder_point_units),
                    stockout_prob_48h=max(existing.stockout_prob_48h, item.stockout_prob_48h),
                    stockout_prob_72h=max(existing.stockout_prob_72h, item.stockout_prob_72h),
                )

        items = tuple(
            sorted(merged_by_order_sku.values(), key=lambda x: x.stockout_prob_48h, reverse=True)
        )
        subtotal_cents = sum(i.line_total_cents for i in items)
        total_packs = sum(i.recommended_packs for i in items)
        require_kes_cents(subtotal_cents, "subtotal_cents")
        return DraftRestockCart(
            duka_id=duka_id,
            items=items,
            subtotal_cents=subtotal_cents,
            total_recommended_packs=total_packs,
        )
