//! Tripartite Chain-of-Custody Escrow State Machines (B2C & B2B).

use crate::credit::CreditFacility;
use crate::error::{LedgerError, Result};
use crate::ffi_crypto::{
    consttime_eq, sha256, verify_manifest, ShopyManifestDomain, ED25519_PUBKEY_LEN,
    ED25519_SIG_LEN, SHA256_LEN,
};
use crate::ledger::{JournalReceipt, LedgerEngine, Posting, JournalRequest};
use crate::money::{
    allocate_bps_splits, BpsSplitSpec, KesCents, KRA_TOT_BPS, MICRO_ORDER_GATE_CENTS,
};
use chrono::{DateTime, Duration, Utc};
use serde::{Deserialize, Serialize};
use uuid::Uuid;

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct LedgerChartAccounts {
    pub cash_mpesa_buy_goods: Uuid,
    pub escrow_b2c_liability: Uuid,
    pub escrow_b2b_liability: Uuid,
    pub credit_facility_receivable: Uuid,
    pub credit_repayment_clearing: Uuid,
    pub kra_tot_provision_liability: Uuid,
    pub platform_fee_revenue: Uuid,
    pub mpesa_refund_payable: Uuid,
    pub producer_recall_liability: Uuid,
}

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum B2cEscrowState {
    Created,
    EscrowLocked,
    DukaPacked,
    WavedDispatched,
    Settled,
    Dispute30m,
    Refunded,
    Cancelled,
}

impl B2cEscrowState {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Created => "CREATED",
            Self::EscrowLocked => "ESCROW_LOCKED",
            Self::DukaPacked => "DUKA_PACKED",
            Self::WavedDispatched => "WAVED_DISPATCHED",
            Self::Settled => "SETTLED",
            Self::Dispute30m => "DISPUTE_30M",
            Self::Refunded => "REFUNDED",
            Self::Cancelled => "CANCELLED",
        }
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct DispatchBatchRef {
    pub batch_id: Uuid,
    pub rider_id: Uuid,
    pub drop_count: u32,
    pub is_micro_order_wave: bool,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct B2cSplitOutcome {
    pub kra_tot_cents: KesCents,
    pub credit_sweep_cents: KesCents,
    pub rider_fee_cents: KesCents,
    pub platform_fee_cents: KesCents,
    pub duka_net_cents: KesCents,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct B2cOrder {
    pub id: Uuid,
    pub consumer_id: Uuid,
    pub retailer_id: Uuid,
    pub duka_payable_account_id: Uuid,
    pub rider_payable_account_id: Option<Uuid>,
    pub dispatch_batch_id: Option<Uuid>,
    pub total_cents: KesCents,
    pub state: B2cEscrowState,
    pub mpesa_receipt: Option<String>,
    pub otp_salt: [u8; 16],
    pub otp_hash: [u8; SHA256_LEN],
    pub otp_attempts: u8,
    pub delivery_photo_sha256: Option<[u8; SHA256_LEN]>,
    pub delivered_at: Option<DateTime<Utc>>,
    pub last_split: Option<B2cSplitOutcome>,
    pub linked_credit_facility_id: Option<Uuid>,
}

pub fn hash_delivery_otp(salt: &[u8; 16], otp_4_digits: &str) -> Result<[u8; SHA256_LEN]> {
    let mut buf = Vec::with_capacity(16 + otp_4_digits.len());
    buf.extend_from_slice(salt);
    buf.extend_from_slice(otp_4_digits.as_bytes());
    sha256(&buf)
}

impl B2cOrder {
    pub fn new(
        id: Uuid,
        consumer_id: Uuid,
        retailer_id: Uuid,
        duka_payable_account_id: Uuid,
        total_cents: KesCents,
        otp_salt: [u8; 16],
        otp_4_digits: &str,
    ) -> Result<Self> {
        if !total_cents.is_positive() {
            return Err(LedgerError::InvalidAmount(
                "B2C order total_cents must be > 0".to_string(),
            ));
        }
        if otp_4_digits.len() != 4 || !otp_4_digits.bytes().all(|b| b.is_ascii_digit()) {
            return Err(LedgerError::InvalidAmount(
                "B2C delivery OTP must be 4 ASCII digits".to_string(),
            ));
        }
        Ok(Self {
            id,
            consumer_id,
            retailer_id,
            duka_payable_account_id,
            rider_payable_account_id: None,
            dispatch_batch_id: None,
            total_cents,
            state: B2cEscrowState::Created,
            mpesa_receipt: None,
            otp_salt,
            otp_hash: hash_delivery_otp(&otp_salt, otp_4_digits)?,
            otp_attempts: 0,
            delivery_photo_sha256: None,
            delivered_at: None,
            last_split: None,
            linked_credit_facility_id: None,
        })
    }

    /// Lock M-PESA Buy Goods / STK Push funds into B2C Escrow Liability.
    pub fn lock_mpesa_escrow(
        &mut self,
        ledger: &mut LedgerEngine,
        chart: &LedgerChartAccounts,
        idempotency_key: Uuid,
        mpesa_receipt: impl Into<String>,
        paid_cents: KesCents,
    ) -> Result<JournalReceipt> {
        if self.state != B2cEscrowState::Created {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::EscrowLocked.as_str().to_string(),
                reason: "order must be in CREATED state".to_string(),
            });
        }
        if paid_cents != self.total_cents {
            return Err(LedgerError::InvalidAmount(format!(
                "M-PESA payment {} does not match order total {}",
                paid_cents, self.total_cents
            )));
        }
        let receipt_str = mpesa_receipt.into();
        if receipt_str.trim().is_empty() {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::EscrowLocked.as_str().to_string(),
                reason: "empty M-PESA receipt".to_string(),
            });
        }

        let journal = ledger.commit_journal(JournalRequest {
            idempotency_key,
            reference_type: "B2C_ESCROW_LOCK".to_string(),
            reference_id: self.id,
            postings: vec![
                Posting {
                    account_id: chart.cash_mpesa_buy_goods,
                    amount_cents: self.total_cents,
                },
                Posting {
                    account_id: chart.escrow_b2c_liability,
                    amount_cents: self.total_cents.checked_neg()?,
                },
            ],
        })?;

        self.mpesa_receipt = Some(receipt_str);
        self.state = B2cEscrowState::EscrowLocked;
        Ok(journal)
    }

    pub fn mark_duka_packed(&mut self) -> Result<()> {
        if self.state != B2cEscrowState::EscrowLocked {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::DukaPacked.as_str().to_string(),
                reason: "order must be ESCROW_LOCKED before packing".to_string(),
            });
        }
        self.state = B2cEscrowState::DukaPacked;
        Ok(())
    }

    /// Dispatch into EV loop, enforcing the Hard Anti-Subsidy Micro-Order Gate (< KES 250.00).
    pub fn dispatch_with_batch(
        &mut self,
        batch: &DispatchBatchRef,
        rider_payable_account_id: Uuid,
    ) -> Result<()> {
        if self.state != B2cEscrowState::DukaPacked && self.state != B2cEscrowState::EscrowLocked {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::WavedDispatched.as_str().to_string(),
                reason: "order must be ESCROW_LOCKED or DUKA_PACKED".to_string(),
            });
        }
        if self.total_cents < MICRO_ORDER_GATE_CENTS
            && (!batch.is_micro_order_wave || batch.drop_count < 3)
        {
            return Err(LedgerError::AntiSubsidyGateViolation(format!(
                "basket {} < KES 250.00 requires Mtaa Wave compound batch >= 3 drops (got wave={}, drops={})",
                self.total_cents, batch.is_micro_order_wave, batch.drop_count
            )));
        }

        self.dispatch_batch_id = Some(batch.batch_id);
        self.rider_payable_account_id = Some(rider_payable_account_id);
        self.state = B2cEscrowState::WavedDispatched;
        Ok(())
    }

    /// Verify 4-digit OTP + doorstep photo SHA-256 and execute atomic T+0 split settlement.
    #[allow(clippy::too_many_arguments)]
    pub fn verify_otp_and_settle(
        &mut self,
        ledger: &mut LedgerEngine,
        chart: &LedgerChartAccounts,
        idempotency_key: Uuid,
        submitted_otp: &str,
        delivery_photo_sha256: [u8; SHA256_LEN],
        delivered_at: DateTime<Utc>,
        rider_fee_bps: u32,
        platform_fee_bps: u32,
        mut credit_facility: Option<&mut CreditFacility>,
    ) -> Result<JournalReceipt> {
        if self.state != B2cEscrowState::WavedDispatched {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::Settled.as_str().to_string(),
                reason: "order must be WAVED_DISPATCHED".to_string(),
            });
        }
        if self.otp_attempts >= 3 {
            return Err(LedgerError::OtpVerificationFailed);
        }

        let candidate_hash = hash_delivery_otp(&self.otp_salt, submitted_otp)?;
        if !consttime_eq(&candidate_hash, &self.otp_hash) {
            self.otp_attempts = self.otp_attempts.saturating_add(1);
            return Err(LedgerError::OtpVerificationFailed);
        }

        let rider_acc = self
            .rider_payable_account_id
            .ok_or(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::Settled.as_str().to_string(),
                reason: "missing rider_payable_account_id".to_string(),
            })?;

        let sum_fixed_bps = KRA_TOT_BPS
            .checked_add(rider_fee_bps)
            .and_then(|x| x.checked_add(platform_fee_bps))
            .ok_or(LedgerError::ArithmeticOverflow)?;
        if sum_fixed_bps >= 10_000 {
            return Err(LedgerError::InvalidSplitConfig(
                "KRA TOT + rider + platform bps must be < 10000".to_string(),
            ));
        }
        let duka_gross_bps = 10_000 - sum_fixed_bps;

        #[derive(Copy, Clone, Eq, PartialEq)]
        enum Target {
            Kra,
            Rider,
            Platform,
            Duka,
        }

        let splits = allocate_bps_splits(
            self.total_cents,
            &[
                BpsSplitSpec {
                    key: Target::Kra,
                    bps: KRA_TOT_BPS,
                },
                BpsSplitSpec {
                    key: Target::Rider,
                    bps: rider_fee_bps,
                },
                BpsSplitSpec {
                    key: Target::Platform,
                    bps: platform_fee_bps,
                },
                BpsSplitSpec {
                    key: Target::Duka,
                    bps: duka_gross_bps,
                },
            ],
        )?;

        let mut kra_cents = KesCents::ZERO;
        let mut rider_cents = KesCents::ZERO;
        let mut platform_cents = KesCents::ZERO;
        let mut duka_gross_cents = KesCents::ZERO;
        for (target, amt) in splits {
            match target {
                Target::Kra => kra_cents = amt,
                Target::Rider => rider_cents = amt,
                Target::Platform => platform_cents = amt,
                Target::Duka => duka_gross_cents = amt,
            }
        }

        // Closed-loop 12-15% split deduction on duka payout, capped at facility outstanding & duka gross
        let mut credit_sweep_cents = KesCents::ZERO;
        let mut facility_id = None;
        if let Some(ref mut fac) = credit_facility {
            if fac.retailer_id != self.retailer_id {
                return Err(LedgerError::ClosedLoopCreditViolation(
                    "credit facility retailer_id mismatch".to_string(),
                ));
            }
            let desired_sweep = fac.compute_b2c_split_sweep(self.total_cents)?;
            credit_sweep_cents = desired_sweep.min(duka_gross_cents);
            if credit_sweep_cents.is_positive() {
                fac.record_repayment(credit_sweep_cents)?;
                facility_id = Some(fac.id);
            }
        }

        let duka_net_cents = duka_gross_cents.checked_sub(credit_sweep_cents)?;

        let mut postings = Vec::with_capacity(6);
        postings.push(Posting {
            account_id: chart.escrow_b2c_liability,
            amount_cents: self.total_cents,
        });
        if kra_cents.is_positive() {
            postings.push(Posting {
                account_id: chart.kra_tot_provision_liability,
                amount_cents: kra_cents.checked_neg()?,
            });
        }
        if credit_sweep_cents.is_positive() {
            postings.push(Posting {
                account_id: chart.credit_repayment_clearing,
                amount_cents: credit_sweep_cents.checked_neg()?,
            });
        }
        if rider_cents.is_positive() {
            postings.push(Posting {
                account_id: rider_acc,
                amount_cents: rider_cents.checked_neg()?,
            });
        }
        if platform_cents.is_positive() {
            postings.push(Posting {
                account_id: chart.platform_fee_revenue,
                amount_cents: platform_cents.checked_neg()?,
            });
        }
        if duka_net_cents.is_positive() {
            postings.push(Posting {
                account_id: self.duka_payable_account_id,
                amount_cents: duka_net_cents.checked_neg()?,
            });
        }

        let journal = ledger.commit_journal(JournalRequest {
            idempotency_key,
            reference_type: "B2C_T0_SPLIT_SETTLEMENT".to_string(),
            reference_id: self.id,
            postings,
        })?;

        self.delivery_photo_sha256 = Some(delivery_photo_sha256);
        self.delivered_at = Some(delivered_at);
        self.linked_credit_facility_id = facility_id;
        self.last_split = Some(B2cSplitOutcome {
            kra_tot_cents: kra_cents,
            credit_sweep_cents,
            rider_fee_cents: rider_cents,
            platform_fee_cents: platform_cents,
            duka_net_cents,
        });
        self.state = B2cEscrowState::Settled;
        Ok(journal)
    }

    pub fn open_30m_dispute(&mut self, opened_at: DateTime<Utc>) -> Result<()> {
        if self.state != B2cEscrowState::Settled {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::Dispute30m.as_str().to_string(),
                reason: "dispute requires SETTLED state".to_string(),
            });
        }
        let delivered_at = self.delivered_at.ok_or(LedgerError::DisputeWindowExpired)?;
        if opened_at < delivered_at || (opened_at - delivered_at) > Duration::minutes(30) {
            return Err(LedgerError::DisputeWindowExpired);
        }
        self.state = B2cEscrowState::Dispute30m;
        Ok(())
    }

    /// Compensating double-entry reversal refunding the full B2C basket upon approved 30-min dispute.
    pub fn approve_refund_reversal(
        &mut self,
        ledger: &mut LedgerEngine,
        chart: &LedgerChartAccounts,
        idempotency_key: Uuid,
        counterfeit_producer_recall: bool,
    ) -> Result<JournalReceipt> {
        if self.state != B2cEscrowState::Dispute30m {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::Refunded.as_str().to_string(),
                reason: "refund requires DISPUTE_30M state".to_string(),
            });
        }
        let split = self
            .last_split
            .clone()
            .ok_or(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2cEscrowState::Refunded.as_str().to_string(),
                reason: "missing settlement split snapshot".to_string(),
            })?;

        let mut postings = Vec::with_capacity(6);
        if counterfeit_producer_recall {
            postings.push(Posting {
                account_id: chart.producer_recall_liability,
                amount_cents: self.total_cents,
            });
        } else {
            let rider_acc = self
                .rider_payable_account_id
                .ok_or(LedgerError::IllegalStateTransition {
                    from: self.state.as_str().to_string(),
                    to: B2cEscrowState::Refunded.as_str().to_string(),
                    reason: "missing rider account".to_string(),
                })?;
            if split.kra_tot_cents.is_positive() {
                postings.push(Posting {
                    account_id: chart.kra_tot_provision_liability,
                    amount_cents: split.kra_tot_cents,
                });
            }
            if split.credit_sweep_cents.is_positive() {
                postings.push(Posting {
                    account_id: chart.credit_repayment_clearing,
                    amount_cents: split.credit_sweep_cents,
                });
            }
            if split.rider_fee_cents.is_positive() {
                postings.push(Posting {
                    account_id: rider_acc,
                    amount_cents: split.rider_fee_cents,
                });
            }
            if split.platform_fee_cents.is_positive() {
                postings.push(Posting {
                    account_id: chart.platform_fee_revenue,
                    amount_cents: split.platform_fee_cents,
                });
            }
            if split.duka_net_cents.is_positive() {
                postings.push(Posting {
                    account_id: self.duka_payable_account_id,
                    amount_cents: split.duka_net_cents,
                });
            }
        }

        postings.push(Posting {
            account_id: chart.mpesa_refund_payable,
            amount_cents: self.total_cents.checked_neg()?,
        });

        let journal = ledger.commit_journal(JournalRequest {
            idempotency_key,
            reference_type: "B2C_DISPUTE_REFUND_REVERSAL".to_string(),
            reference_id: self.id,
            postings,
        })?;

        self.state = B2cEscrowState::Refunded;
        Ok(journal)
    }
}

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum B2bEscrowState {
    Created,
    EscrowLocked,
    InTransit,
    Settled,
    Disputed,
    Refunded,
    Cancelled,
}

impl B2bEscrowState {
    pub fn as_str(self) -> &'static str {
        match self {
            Self::Created => "CREATED",
            Self::EscrowLocked => "ESCROW_LOCKED",
            Self::InTransit => "IN_TRANSIT",
            Self::Settled => "SETTLED",
            Self::Disputed => "DISPUTED",
            Self::Refunded => "REFUNDED",
            Self::Cancelled => "CANCELLED",
        }
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct B2bOrder {
    pub id: Uuid,
    pub retailer_id: Uuid,
    pub producer_id: Uuid,
    pub producer_settlement_account_id: Uuid,
    pub credit_facility_id: Option<Uuid>,
    pub total_cents: KesCents,
    pub state: B2bEscrowState,
    #[serde(with = "crate::ffi_crypto::serde_opt_sig64")]
    pub producer_qr_sig: Option<[u8; ED25519_SIG_LEN]>,
    #[serde(with = "crate::ffi_crypto::serde_opt_sig64")]
    pub retailer_qr_sig: Option<[u8; ED25519_SIG_LEN]>,
}

impl B2bOrder {
    pub fn new(
        ledger: &LedgerEngine,
        id: Uuid,
        retailer_id: Uuid,
        producer_id: Uuid,
        producer_settlement_account_id: Uuid,
        total_cents: KesCents,
    ) -> Result<Self> {
        if !total_cents.is_positive() {
            return Err(LedgerError::InvalidAmount(
                "B2B order total_cents must be > 0".to_string(),
            ));
        }
        let acc = ledger
            .account(producer_settlement_account_id)
            .ok_or(LedgerError::UnknownAccount(producer_settlement_account_id))?;
        if !acc.is_producer_settlement {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "B2B destination must be a verified producer settlement account".to_string(),
            ));
        }

        Ok(Self {
            id,
            retailer_id,
            producer_id,
            producer_settlement_account_id,
            credit_facility_id: None,
            total_cents,
            state: B2bEscrowState::Created,
            producer_qr_sig: None,
            retailer_qr_sig: None,
        })
    }

    /// Lock B2B funds via closed-loop inventory credit (100% direct to producer settlement).
    pub fn lock_with_closed_loop_credit(
        &mut self,
        ledger: &mut LedgerEngine,
        chart: &LedgerChartAccounts,
        facility: &CreditFacility,
        idempotency_key: Uuid,
    ) -> Result<JournalReceipt> {
        if self.state != B2bEscrowState::Created {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2bEscrowState::EscrowLocked.as_str().to_string(),
                reason: "B2B order must be in CREATED state".to_string(),
            });
        }
        if facility.linked_b2b_order_id != self.id
            || facility.retailer_id != self.retailer_id
            || facility.producer_settlement_account_id != self.producer_settlement_account_id
            || facility.principal_cents != self.total_cents
        {
            return Err(LedgerError::ClosedLoopCreditViolation(
                "closed-loop credit facility does not match B2B invoice & verified producer"
                    .to_string(),
            ));
        }

        let journal = ledger.commit_journal(JournalRequest {
            idempotency_key,
            reference_type: "B2B_CLOSED_LOOP_CREDIT_LOCK".to_string(),
            reference_id: self.id,
            postings: vec![
                Posting {
                    account_id: chart.credit_facility_receivable,
                    amount_cents: self.total_cents,
                },
                Posting {
                    account_id: chart.escrow_b2b_liability,
                    amount_cents: self.total_cents.checked_neg()?,
                },
            ],
        })?;

        self.credit_facility_id = Some(facility.id);
        self.state = B2bEscrowState::EscrowLocked;
        Ok(journal)
    }

    pub fn mark_in_transit(&mut self) -> Result<()> {
        if self.state != B2bEscrowState::EscrowLocked {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2bEscrowState::InTransit.as_str().to_string(),
                reason: "B2B order must be ESCROW_LOCKED".to_string(),
            });
        }
        self.state = B2bEscrowState::InTransit;
        Ok(())
    }

    /// Release B2B escrow ONLY after verifying Dual QR-Handshake Ed25519 signatures via crypto_vault.
    #[allow(clippy::too_many_arguments)]
    pub fn settle_dual_qr_handshake(
        &mut self,
        ledger: &mut LedgerEngine,
        chart: &LedgerChartAccounts,
        idempotency_key: Uuid,
        qr_challenge_payload: &[u8],
        producer_pubkey: &[u8; ED25519_PUBKEY_LEN],
        producer_sig: &[u8; ED25519_SIG_LEN],
        retailer_pubkey: &[u8; ED25519_PUBKEY_LEN],
        retailer_sig: &[u8; ED25519_SIG_LEN],
    ) -> Result<JournalReceipt> {
        if self.state != B2bEscrowState::InTransit {
            return Err(LedgerError::IllegalStateTransition {
                from: self.state.as_str().to_string(),
                to: B2bEscrowState::Settled.as_str().to_string(),
                reason: "B2B order must be IN_TRANSIT".to_string(),
            });
        }

        verify_manifest(
            ShopyManifestDomain::B2bQrChallenge,
            qr_challenge_payload,
            producer_pubkey,
            producer_sig,
        )?;
        verify_manifest(
            ShopyManifestDomain::B2bQrChallenge,
            qr_challenge_payload,
            retailer_pubkey,
            retailer_sig,
        )?;

        let journal = ledger.commit_journal(JournalRequest {
            idempotency_key,
            reference_type: "B2B_DUAL_QR_SETTLEMENT".to_string(),
            reference_id: self.id,
            postings: vec![
                Posting {
                    account_id: chart.escrow_b2b_liability,
                    amount_cents: self.total_cents,
                },
                Posting {
                    account_id: self.producer_settlement_account_id,
                    amount_cents: self.total_cents.checked_neg()?,
                },
            ],
        })?;

        self.producer_qr_sig = Some(*producer_sig);
        self.retailer_qr_sig = Some(*retailer_sig);
        self.state = B2bEscrowState::Settled;
        Ok(journal)
    }
}
