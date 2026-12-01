//! Closed-loop inventory credit accounting (CBK NDTCP & Business Laws Amendment Act 2024).
//!
//! Enforces:
//! - Zero cash disbursement: 100% direct settlement into verified producer B2B accounts.
//! - Credit principal cap: 40% to 50% (`cap_bps` in 4000..=5000) of verified 14-day POS COGS turnover.
//! - Automated 12% to 15% (`1200..=1500` bps) Daraja split sweep on digital B2C payouts.
//! - 9:00 PM EAT (UTC+3) M-PESA Ratiba standing-order sweep computation.

use crate::error::{LedgerError, Result};
use crate::ledger::LedgerEngine;
use crate::money::KesCents;
use chrono::{DateTime, FixedOffset, Timelike, Utc};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

pub const MIN_CREDIT_CAP_BPS: u32 = 4_000; // 40.00%
pub const MAX_CREDIT_CAP_BPS: u32 = 5_000; // 50.00%
pub const MIN_SPLIT_SWEEP_BPS: u32 = 1_200; // 12.00%
pub const MAX_SPLIT_SWEEP_BPS: u32 = 1_500; // 15.00%

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum HitlReviewStatus {
    Pending24h,
    Approved,
    Overridden,
    Upheld,
}

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum RepaymentChannel {
    DarajaSplitSweep,
    MpesaRatiba2100Eat,
    ManualPaybill,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct CreditFacility {
    pub id: Uuid,
    pub retailer_id: Uuid,
    pub ndtcp_partner_id: String,
    pub linked_b2b_order_id: Uuid,
    pub producer_settlement_account_id: Uuid,
    pub principal_cents: KesCents,
    pub repaid_cents: KesCents,
    pub verified_14d_cogs_cents: KesCents,
    pub split_sweep_bps: u32,
    pub daily_ratiba_target_cents: KesCents,
    pub ratiba_mandate_id: String,
    pub shap_reason_codes: serde_json::Value,
    pub explanation_en: String,
    pub explanation_sw: String,
    pub hitl_review_status: HitlReviewStatus,
    pub crb_reported: bool,
}

impl CreditFacility {
    #[allow(clippy::too_many_arguments)]
    pub fn open_closed_loop(
        ledger: &LedgerEngine,
        id: Uuid,
        retailer_id: Uuid,
        ndtcp_partner_id: impl Into<String>,
        linked_b2b_order_id: Uuid,
        producer_settlement_account_id: Uuid,
        principal_cents: KesCents,
        verified_14d_cogs_cents: KesCents,
        cap_bps: u32,
        split_sweep_bps: u32,
        daily_ratiba_target_cents: KesCents,
        ratiba_mandate_id: impl Into<String>,
        shap_reason_codes: serde_json::Value,
        explanation_en: impl Into<String>,
        explanation_sw: impl Into<String>,
        hitl_review_status: HitlReviewStatus,
    ) -> Result<Self> {
        if !principal_cents.is_positive() || !verified_14d_cogs_cents.is_positive() {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "principal and 14-day COGS must be strictly positive".to_string(),
            ));
        }
        if !(MIN_CREDIT_CAP_BPS..=MAX_CREDIT_CAP_BPS).contains(&cap_bps) {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "credit cap_bps {} outside allowed 40%-50% (4000..=5000 bps)",
                cap_bps
            )));
        }
        if !(MIN_SPLIT_SWEEP_BPS..=MAX_SPLIT_SWEEP_BPS).contains(&split_sweep_bps) {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "split_sweep_bps {} outside allowed 12%-15% (1200..=1500 bps)",
                split_sweep_bps
            )));
        }
        if !shap_reason_codes.is_object() {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "ODPC Sec 35 shap_reason_codes must be a JSON object".to_string(),
            ));
        }
        let en = explanation_en.into();
        let sw = explanation_sw.into();
        if en.trim().is_empty() || sw.trim().is_empty() {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "ODPC Sec 35 requires bilingual EN and SW explanations".to_string(),
            ));
        }

        // Verify zero cash disbursement: destination MUST be a verified producer settlement account
        let dest_acc = ledger
            .account(producer_settlement_account_id)
            .ok_or(LedgerError::UnknownAccount(producer_settlement_account_id))?;
        if !dest_acc.is_producer_settlement {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "account {} is not a verified producer B2B settlement account (zero cash loans allowed)",
                producer_settlement_account_id
            )));
        }

        let max_allowed = verified_14d_cogs_cents.mul_bps_floor(cap_bps)?;
        if principal_cents > max_allowed {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "requested principal {} exceeds {} bps cap {} of 14d COGS {}",
                principal_cents, cap_bps, max_allowed, verified_14d_cogs_cents
            )));
        }

        if hitl_review_status == HitlReviewStatus::Pending24h
            || hitl_review_status == HitlReviewStatus::Upheld
        {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "credit facility cannot disburse while HITL review is pending or denial upheld"
                    .to_string(),
            ));
        }

        Ok(Self {
            id,
            retailer_id,
            ndtcp_partner_id: ndtcp_partner_id.into(),
            linked_b2b_order_id,
            producer_settlement_account_id,
            principal_cents,
            repaid_cents: KesCents::ZERO,
            verified_14d_cogs_cents,
            split_sweep_bps,
            daily_ratiba_target_cents,
            ratiba_mandate_id: ratiba_mandate_id.into(),
            shap_reason_codes,
            explanation_en: en,
            explanation_sw: sw,
            hitl_review_status,
            crb_reported: true,
        })
    }

    pub fn outstanding_cents(&self) -> Result<KesCents> {
        self.principal_cents.checked_sub(self.repaid_cents)
    }

    /// Compute capped split sweep deduction (12-15% of B2C order value, capped at outstanding balance).
    pub fn compute_b2c_split_sweep(&self, b2c_gross_cents: KesCents) -> Result<KesCents> {
        let outstanding = self.outstanding_cents()?;
        if outstanding.is_zero() {
            return Ok(KesCents::ZERO);
        }
        let raw_sweep = b2c_gross_cents.mul_bps_floor(self.split_sweep_bps)?;
        Ok(raw_sweep.min(outstanding))
    }

    /// Compute 9:00 PM EAT (UTC+3) M-PESA Ratiba standing-order collection for any remaining
    /// daily target shortfall after intraday B2C split sweeps, clamped to outstanding balance.
    pub fn compute_ratiba_2100_eat_sweep(
        &self,
        now_utc: DateTime<Utc>,
        intraday_split_repaid_cents: KesCents,
    ) -> Result<KesCents> {
        let eat_offset = FixedOffset::east_opt(3 * 3600).expect("valid UTC+3 offset");
        let now_eat = now_utc.with_timezone(&eat_offset);
        if now_eat.hour() < 21 {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "Ratiba sweep executes at/after 21:00 EAT (current EAT hour: {})",
                now_eat.hour()
            )));
        }

        let outstanding = self.outstanding_cents()?;
        if outstanding.is_zero() {
            return Ok(KesCents::ZERO);
        }

        let shortfall = if intraday_split_repaid_cents >= self.daily_ratiba_target_cents {
            KesCents::ZERO
        } else {
            self.daily_ratiba_target_cents
                .checked_sub(intraday_split_repaid_cents)?
        };
        Ok(shortfall.min(outstanding))
    }

    pub fn record_repayment(&mut self, amount: KesCents) -> Result<()> {
        if !amount.is_positive() {
            return Err(LedgerError::InvalidAmount(
                "repayment amount must be > 0".to_string(),
            ));
        }
        let outstanding = self.outstanding_cents()?;
        if amount > outstanding {
            return Err(LedgerError::ClosedLoopCreditViolation(format!(
                "repayment {} exceeds outstanding credit balance {}",
                amount, outstanding
            )));
        }
        self.repaid_cents = self.repaid_cents.checked_add(amount)?;
        Ok(())
    }
}
