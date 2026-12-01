"""Exact integer KES cent arithmetic helpers for Project SHOPY Layer 4 ML."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Final

CENTS_PER_KES: Final[int] = 100
ANTI_SUBSIDY_THRESHOLD_CENTS: Final[int] = 25_000  # KES 250.00
CREDIT_MIN_CAP_BPS: Final[int] = 4_000  # 40.00%
CREDIT_MAX_CAP_BPS: Final[int] = 5_000  # 50.00%


class MonetaryTypeError(TypeError):
    """Raised when a floating-point value is passed into a monetary field."""


def require_kes_cents(value: int, field_name: str = "amount_cents", allow_negative: bool = False) -> int:
    """Validate that a monetary quantity is a strict int (never bool/float) representing KES cents."""
    if isinstance(value, bool) or not isinstance(value, int):
        raise MonetaryTypeError(
            f"{field_name} must be an exact int (KES cents), got {type(value).__name__}"
        )
    if not allow_negative and value < 0:
        raise ValueError(f"{field_name} must be non-negative, got {value}")
    if value < -(2**63) or value > (2**63 - 1):
        raise OverflowError(f"{field_name} exceeds signed 64-bit integer range: {value}")
    return value


def bps_of_cents_floor(amount_cents: int, bps: int) -> int:
    """Compute floor(amount_cents * bps / 10_000) in exact integer arithmetic."""
    cents = require_kes_cents(amount_cents, "amount_cents", allow_negative=True)
    if isinstance(bps, bool) or not isinstance(bps, int) or bps < 0 or bps > 100_000:
        raise ValueError(f"bps must be integer in [0, 100000], got {bps!r}")
    return (cents * bps) // 10_000


def format_kes_cents(amount_cents: int) -> str:
    """Format exact integer cents as 'KES 1,234.50' using integer div/mod only."""
    cents = require_kes_cents(amount_cents, "amount_cents", allow_negative=True)
    sign = "-" if cents < 0 else ""
    abs_val = abs(cents)
    whole = abs_val // CENTS_PER_KES
    rem = abs_val % CENTS_PER_KES
    return f"{sign}KES {whole:,}.{rem:02d}"


@dataclass(frozen=True)
class KesAmount:
    """Immutable 64-bit integer KES cents wrapper."""

    cents: int

    def __post_init__(self) -> None:
        require_kes_cents(self.cents, "cents", allow_negative=True)

    def format_kes(self) -> str:
        return format_kes_cents(self.cents)
