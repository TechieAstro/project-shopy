use thiserror::Error;
use uuid::Uuid;

#[derive(Debug, Error)]
pub enum LedgerError {
    #[error("cryptographic vault error (code {0})")]
    CryptoVault(i32),

    #[error("signature verification failed")]
    SignatureInvalid,

    #[error("monetary arithmetic overflow")]
    ArithmeticOverflow,

    #[error("invalid monetary amount: {0}")]
    InvalidAmount(String),

    #[error("invalid basis-point split specification: {0}")]
    InvalidSplitConfig(String),

    #[error("journal {0} is unbalanced (sum of postings = {1} cents) or has < 2 postings")]
    UnbalancedJournal(Uuid, i128),

    #[error("zero posting amount is forbidden")]
    ZeroPosting,

    #[error("unknown ledger account {0}")]
    UnknownAccount(Uuid),

    #[error("idempotency key {0} already committed with a different payload digest")]
    IdempotencyConflict(Uuid),

    #[error("illegal escrow transition from {from} to {to}: {reason}")]
    IllegalStateTransition {
        from: String,
        to: String,
        reason: String,
    },

    #[error("hard anti-subsidy micro-order gate violation: {0}")]
    AntiSubsidyGateViolation(String),

    #[error("closed-loop credit invariant violation: {0}")]
    ClosedLoopCreditViolation(String),

    #[error("OTP verification failed (attempts exhausted or mismatch)")]
    OtpVerificationFailed,

    #[error("30-minute B2C dispute window expired")]
    DisputeWindowExpired,

    #[error("order {0} not found")]
    OrderNotFound(Uuid),

    #[error("credit facility {0} not found")]
    CreditFacilityNotFound(Uuid),

    #[error("database persistence error: {0}")]
    Database(#[from] sqlx::Error),
}

pub type Result<T> = std::result::Result<T, LedgerError>;
