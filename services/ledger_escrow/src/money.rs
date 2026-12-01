//! Exact 64-bit integer-cent KES monetary arithmetic (zero floating-point types permitted).

use crate::error::{LedgerError, Result};
use serde::{Deserialize, Serialize};
use std::fmt;

/// Basis-points denominator (10,000 bps = 100.00%).
pub const BPS_DENOMINATOR: i128 = 10_000;

/// Hard Anti-Subsidy Micro-Order Gate threshold: KES 250.00 = 25,000 cents.
pub const MICRO_ORDER_GATE_CENTS: KesCents = KesCents(25_000);

/// KRA Turnover Tax rate: 1.5% = 150 bps.
pub const KRA_TOT_BPS: u32 = 150;

/// Signed 64-bit integer currency in hundredths of KES (cents).
/// $1.00\text{ KES} = 100\text{ cents}$.
#[derive(Copy, Clone, Debug, Eq, PartialEq, Ord, PartialOrd, Hash, Serialize, Deserialize)]
#[repr(transparent)]
pub struct KesCents(i64);

impl KesCents {
    pub const ZERO: Self = Self(0);

    #[inline]
    pub const fn from_i64(cents: i64) -> Self {
        Self(cents)
    }

    #[inline]
    pub const fn from_kes_whole(kes: i64) -> Result<Self> {
        match kes.checked_mul(100) {
            Some(c) => Ok(Self(c)),
            None => Err(LedgerError::ArithmeticOverflow),
        }
    }

    #[inline]
    pub const fn as_i64(self) -> i64 {
        self.0
    }

    #[inline]
    pub const fn is_positive(self) -> bool {
        self.0 > 0
    }

    #[inline]
    pub const fn is_zero(self) -> bool {
        self.0 == 0
    }

    #[inline]
    pub fn checked_add(self, rhs: Self) -> Result<Self> {
        self.0
            .checked_add(rhs.0)
            .map(Self)
            .ok_or(LedgerError::ArithmeticOverflow)
    }

    #[inline]
    pub fn checked_sub(self, rhs: Self) -> Result<Self> {
        self.0
            .checked_sub(rhs.0)
            .map(Self)
            .ok_or(LedgerError::ArithmeticOverflow)
    }

    #[inline]
    pub fn checked_neg(self) -> Result<Self> {
        self.0
            .checked_neg()
            .map(Self)
            .ok_or(LedgerError::ArithmeticOverflow)
    }

    #[inline]
    pub fn try_from_i128(val: i128) -> Result<Self> {
        i64::try_from(val)
            .map(Self)
            .map_err(|_| LedgerError::ArithmeticOverflow)
    }

    /// Compute floor(self * bps / 10_000) using i128 intermediate without floats.
    pub fn mul_bps_floor(self, bps: u32) -> Result<Self> {
        if self.0 < 0 {
            return Err(LedgerError::InvalidAmount(
                "mul_bps_floor requires non-negative KesCents".to_string(),
            ));
        }
        let prod = (self.0 as i128) * (bps as i128);
        Self::try_from_i128(prod / BPS_DENOMINATOR)
    }
}

impl fmt::Display for KesCents {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        let sign = if self.0 < 0 { "-" } else { "" };
        let abs = (self.0 as i128).abs();
        write!(f, "{}KES {}.{:02}", sign, abs / 100, abs % 100)
    }
}

#[derive(Copy, Clone, Debug, Eq, PartialEq)]
pub struct BpsSplitSpec<K: Copy> {
    pub key: K,
    pub bps: u32,
}

/// Exact integer split allocation using Hamilton's Largest-Remainder method (Theorem 2).
///
/// Guarantees:
/// - Total allocated sum == `total` (zero cents created or lost).
/// - Deterministic tie-breaking by slice index (canonical priority order).
/// - Strict i128 intermediate arithmetic (zero floating-point operations).
pub fn allocate_bps_splits<K: Copy>(
    total: KesCents,
    specs: &[BpsSplitSpec<K>],
) -> Result<Vec<(K, KesCents)>> {
    if total.as_i64() <= 0 {
        return Err(LedgerError::InvalidAmount(
            "split allocation total must be > 0".to_string(),
        ));
    }
    if specs.is_empty() {
        return Err(LedgerError::InvalidSplitConfig(
            "at least one split target is required".to_string(),
        ));
    }

    let sum_bps: u64 = specs.iter().map(|s| s.bps as u64).sum();
    if sum_bps != BPS_DENOMINATOR as u64 {
        return Err(LedgerError::InvalidSplitConfig(format!(
            "basis points must sum to 10000, got {}",
            sum_bps
        )));
    }

    let s = total.as_i64() as i128;
    let mut quotas: Vec<i128> = Vec::with_capacity(specs.len());
    let mut remainders: Vec<(i128, usize)> = Vec::with_capacity(specs.len());
    let mut sum_quotas: i128 = 0;

    for (idx, spec) in specs.iter().enumerate() {
        let num = s * (spec.bps as i128);
        let q = num / BPS_DENOMINATOR;
        let r = num % BPS_DENOMINATOR;
        quotas.push(q);
        remainders.push((r, idx));
        sum_quotas += q;
    }

    let delta = s - sum_quotas;
    debug_assert!(delta >= 0 && delta < specs.len() as i128);

    // Sort descending by remainder, breaking ties by lower canonical slice index
    remainders.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| a.1.cmp(&b.1)));

    for &(_, idx) in remainders.iter().take(delta as usize) {
        quotas[idx] += 1;
    }

    let mut out = Vec::with_capacity(specs.len());
    for (idx, spec) in specs.iter().enumerate() {
        out.push((spec.key, KesCents::try_from_i128(quotas[idx])?));
    }
    Ok(out)
}
