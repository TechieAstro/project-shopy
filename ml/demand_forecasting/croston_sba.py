"""Intermittent demand estimators: Croston (1972) and Syntetos-Boylan Approximation (SBA).

Calibrated for lumpy informal Kenyan duka retail SKUs (both whole packs and
fractional kadogo base units with frequent zero-demand days).
"""

from __future__ import annotations

from dataclasses import dataclass
from enum import Enum
import math
from typing import Sequence


class IntermittentPattern(str, Enum):
    SMOOTH = "SMOOTH"
    ERRATIC = "ERRATIC"
    INTERMITTENT = "INTERMITTENT"
    LUMPY = "LUMPY"


@dataclass(frozen=True)
class IntermittentEstimate:
    method: str
    demand_rate_per_day: float
    expected_nonzero_size: float
    expected_interval_days: float
    size_cv_squared: float
    adi: float
    pattern: IntermittentPattern
    overdispersion_factor: float


def classify_demand_pattern(series: Sequence[int | float]) -> tuple[float, float, IntermittentPattern]:
    """Classify demand series on the Syntetos-Boylan-Croston (ADI, CV^2) grid."""
    if not series:
        return 1.0, 0.0, IntermittentPattern.SMOOTH

    nonzero = [float(x) for x in series if float(x) > 0.0]
    if not nonzero:
        return float(len(series)), 0.0, IntermittentPattern.INTERMITTENT

    adi = float(len(series)) / float(len(nonzero))
    mean_nz = sum(nonzero) / float(len(nonzero))
    if mean_nz <= 0.0 or len(nonzero) == 1:
        cv2 = 0.0
    else:
        var_nz = sum((x - mean_nz) ** 2 for x in nonzero) / float(len(nonzero) - 1)
        cv2 = var_nz / (mean_nz ** 2)

    if adi < 1.32 and cv2 < 0.49:
        pattern = IntermittentPattern.SMOOTH
    elif adi < 1.32 and cv2 >= 0.49:
        pattern = IntermittentPattern.ERRATIC
    elif adi >= 1.32 and cv2 < 0.49:
        pattern = IntermittentPattern.INTERMITTENT
    else:
        pattern = IntermittentPattern.LUMPY

    return adi, cv2, pattern


def _run_croston_core(
    series: Sequence[int | float],
    alpha_size: float = 0.15,
    alpha_interval: float = 0.15,
) -> tuple[float, float, float, float, IntermittentPattern, float]:
    if not (0.0 < alpha_size <= 1.0) or not (0.0 < alpha_interval <= 1.0):
        raise ValueError("Smoothing factors alpha_size and alpha_interval must be in (0, 1]")
    if not series:
        raise ValueError("Demand series must not be empty")

    values = [max(0.0, float(v)) for v in series]
    adi, cv2, pattern = classify_demand_pattern(values)

    nonzero_indices = [idx for idx, val in enumerate(values) if val > 0.0]
    if not nonzero_indices:
        return 0.0, 0.0, float(len(values)), cv2, pattern, 1.0

    # Initialize z_hat and p_hat from first nonzero observation (or sample means if dense)
    first_idx = nonzero_indices[0]
    z_hat = values[first_idx]
    p_hat = max(1.0, float(first_idx + 1))
    last_nz_idx = first_idx

    for idx in nonzero_indices[1:]:
        interval = float(idx - last_nz_idx)
        z_hat = alpha_size * values[idx] + (1.0 - alpha_size) * z_hat
        p_hat = alpha_interval * interval + (1.0 - alpha_interval) * p_hat
        last_nz_idx = idx

    # Estimate empirical overdispersion (Var / Mean) across the horizon
    n = float(len(values))
    sample_mean = sum(values) / n
    if n > 1.0 and sample_mean > 0.0:
        sample_var = sum((x - sample_mean) ** 2 for x in values) / (n - 1.0)
        overdispersion = max(1.0, sample_var / sample_mean)
    else:
        overdispersion = max(1.0, 1.0 + cv2)

    p_hat = max(1.0, p_hat)
    return z_hat, p_hat, adi, cv2, pattern, overdispersion


def croston_forecast(
    series: Sequence[int | float],
    alpha_size: float = 0.15,
    alpha_interval: float = 0.15,
) -> IntermittentEstimate:
    """Classical Croston (1972) intermittent demand estimator."""
    z_hat, p_hat, adi, cv2, pattern, overdispersion = _run_croston_core(
        series, alpha_size=alpha_size, alpha_interval=alpha_interval
    )
    rate = 0.0 if z_hat <= 0.0 else z_hat / p_hat
    return IntermittentEstimate(
        method="CROSTON",
        demand_rate_per_day=rate,
        expected_nonzero_size=z_hat,
        expected_interval_days=p_hat,
        size_cv_squared=cv2,
        adi=adi,
        pattern=pattern,
        overdispersion_factor=overdispersion,
    )


def sba_forecast(
    series: Sequence[int | float],
    alpha_size: float = 0.15,
    alpha_interval: float = 0.15,
) -> IntermittentEstimate:
    """Syntetos-Boylan Approximation (SBA) with (1 - alpha_p / 2) debiasing factor."""
    z_hat, p_hat, adi, cv2, pattern, overdispersion = _run_croston_core(
        series, alpha_size=alpha_size, alpha_interval=alpha_interval
    )
    debias = 1.0 - (alpha_interval / 2.0)
    rate = 0.0 if z_hat <= 0.0 else debias * (z_hat / p_hat)
    # Effective expected interval reflected in debiased estimate
    return IntermittentEstimate(
        method="SBA",
        demand_rate_per_day=rate,
        expected_nonzero_size=z_hat,
        expected_interval_days=p_hat,
        size_cv_squared=cv2,
        adi=adi,
        pattern=pattern,
        overdispersion_factor=overdispersion,
    )
