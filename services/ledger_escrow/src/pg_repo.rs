//! PostgreSQL 17 SQLx persistence adapter honoring SERIALIZABLE isolation and CAK RLS session variables.

use crate::error::Result;
use crate::ledger::{AccountType, JournalReceipt};
use sqlx::{PgPool, Postgres, Transaction};
use uuid::Uuid;

pub struct PgLedgerRepository {
    pool: PgPool,
}

impl PgLedgerRepository {
    pub fn new(pool: PgPool) -> Self {
        Self { pool }
    }

    pub fn pool(&self) -> &PgPool {
        &self.pool
    }

    /// Begin a STRICTLY SERIALIZABLE transaction and bind tenant RLS session variables.
    pub async fn begin_serializable_for_retailer(
        &self,
        retailer_id: Option<Uuid>,
        actor_role: &str,
    ) -> Result<Transaction<'_, Postgres>> {
        let mut tx = self.pool.begin().await?;
        sqlx::query("SET TRANSACTION ISOLATION LEVEL SERIALIZABLE")
            .execute(&mut *tx)
            .await?;
        sqlx::query("SELECT set_config('app.actor_role', $1, true)")
            .bind(actor_role)
            .execute(&mut *tx)
            .await?;

        let retailer_str = retailer_id.map(|id| id.to_string()).unwrap_or_default();
        sqlx::query("SELECT set_config('app.current_retailer_id', $1, true)")
            .bind(retailer_str)
            .execute(&mut *tx)
            .await?;

        Ok(tx)
    }

    pub async fn ensure_account(
        tx: &mut Transaction<'_, Postgres>,
        account_id: Uuid,
        account_code: &str,
        account_type: AccountType,
        owner_entity_id: Option<Uuid>,
        is_producer_settlement: bool,
    ) -> Result<()> {
        let type_str = match account_type {
            AccountType::Asset => "ASSET",
            AccountType::Liability => "LIABILITY",
            AccountType::Equity => "EQUITY",
            AccountType::Revenue => "REVENUE",
            AccountType::Expense => "EXPENSE",
        };
        sqlx::query(
            r#"
            INSERT INTO ledger_accounts (id, account_code, account_type, owner_entity_id, is_producer_settlement)
            VALUES ($1, $2, $3, $4, $5)
            ON CONFLICT (id) DO NOTHING
            "#,
        )
        .bind(account_id)
        .bind(account_code)
        .bind(type_str)
        .bind(owner_entity_id)
        .bind(is_producer_settlement)
        .execute(&mut **tx)
        .await?;
        Ok(())
    }

    pub async fn persist_journal_and_merkle(
        tx: &mut Transaction<'_, Postgres>,
        receipt: &JournalReceipt,
        reference_type: &str,
        reference_id: Uuid,
    ) -> Result<()> {
        sqlx::query(
            r#"
            INSERT INTO ledger_journals (id, idempotency_key, reference_type, reference_id)
            VALUES ($1, $2, $3, $4)
            "#,
        )
        .bind(receipt.journal_id)
        .bind(receipt.idempotency_key)
        .bind(reference_type)
        .bind(reference_id)
        .execute(&mut **tx)
        .await?;

        for p in &receipt.postings {
            sqlx::query(
                r#"
                INSERT INTO ledger_postings (journal_id, account_id, amount_cents)
                VALUES ($1, $2, $3)
                "#,
            )
            .bind(receipt.journal_id)
            .bind(p.account_id)
            .bind(p.amount_cents.as_i64())
            .execute(&mut **tx)
            .await?;
        }

        sqlx::query(
            r#"
            INSERT INTO merkle_audit_chain (prev_hash, leaf_hash, ed25519_sig, payload_ref)
            VALUES ($1, $2, $3, $4)
            "#,
        )
        .bind(receipt.prev_leaf_hash.as_slice())
        .bind(receipt.leaf_hash.as_slice())
        .bind(receipt.ed25519_sig.as_slice())
        .bind(receipt.journal_id)
        .execute(&mut **tx)
        .await?;

        Ok(())
    }

    /// Query merchant inventory strictly under RLS tenant scoping (CAK Section 21(4)).
    pub async fn count_visible_inventory_rows_as_retailer(
        &self,
        retailer_id: Uuid,
        target_retailer_id: Uuid,
    ) -> Result<i64> {
        let mut tx = self
            .begin_serializable_for_retailer(Some(retailer_id), "retailer")
            .await?;
        sqlx::query("SET LOCAL ROLE shopy_retailer_app")
            .execute(&mut *tx)
            .await?;

        let count: i64 = sqlx::query_scalar(
            "SELECT COUNT(*)::bigint FROM retailer_inventory_ledger WHERE retailer_id = $1",
        )
        .bind(target_retailer_id)
        .fetch_one(&mut *tx)
        .await?;

        tx.rollback().await?;
        Ok(count)
    }
}
