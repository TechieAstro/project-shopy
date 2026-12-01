//! Strictly serializable double-entry accounting engine backed by SHA-256 Merkle audit log.

use crate::error::{LedgerError, Result};
use crate::ffi_crypto::{
    hash_audit_entry, sha256, verify_manifest, Ed25519Keypair, MerkleAuditTree,
    ShopyManifestDomain, ED25519_PUBKEY_LEN, ED25519_SIG_LEN, SHA256_LEN,
};
use crate::money::KesCents;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use uuid::Uuid;

#[derive(Copy, Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub enum AccountType {
    Asset,
    Liability,
    Equity,
    Revenue,
    Expense,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct LedgerAccount {
    pub id: Uuid,
    pub account_code: String,
    pub account_type: AccountType,
    pub owner_entity_id: Option<Uuid>,
    pub is_producer_settlement: bool,
    pub balance_cents: KesCents,
}

#[derive(Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
pub struct Posting {
    pub account_id: Uuid,
    /// Non-zero signed integer cents: positive = Debit, negative = Credit.
    pub amount_cents: KesCents,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct JournalRequest {
    pub idempotency_key: Uuid,
    pub reference_type: String,
    pub reference_id: Uuid,
    pub postings: Vec<Posting>,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct JournalReceipt {
    pub journal_id: Uuid,
    pub idempotency_key: Uuid,
    pub seq_no: u64,
    pub prev_leaf_hash: [u8; SHA256_LEN],
    pub leaf_hash: [u8; SHA256_LEN],
    pub merkle_root: [u8; SHA256_LEN],
    #[serde(with = "crate::ffi_crypto::serde_sig64")]
    pub ed25519_sig: [u8; ED25519_SIG_LEN],
    pub postings: Vec<Posting>,
}

#[derive(Clone, Debug)]
struct IdempotencyEntry {
    payload_digest: [u8; SHA256_LEN],
    receipt: JournalReceipt,
}

#[derive(Clone, Debug)]
pub struct AuditChainRecord {
    pub seq_no: u64,
    pub prev_hash: [u8; SHA256_LEN],
    pub leaf_hash: [u8; SHA256_LEN],
    pub ed25519_sig: [u8; ED25519_SIG_LEN],
    pub canonical_payload: Vec<u8>,
}

pub struct LedgerEngine {
    accounts: HashMap<Uuid, LedgerAccount>,
    idempotency_log: HashMap<Uuid, IdempotencyEntry>,
    merkle_tree: MerkleAuditTree,
    chain_records: Vec<AuditChainRecord>,
    prev_leaf_hash: [u8; SHA256_LEN],
    signer: Ed25519Keypair,
}

impl LedgerEngine {
    pub fn new(signer: Ed25519Keypair) -> Result<Self> {
        Ok(Self {
            accounts: HashMap::new(),
            idempotency_log: HashMap::new(),
            merkle_tree: MerkleAuditTree::new(256)?,
            chain_records: Vec::new(),
            prev_leaf_hash: [0u8; SHA256_LEN],
            signer,
        })
    }

    pub fn signer_pubkey(&self) -> &[u8; ED25519_PUBKEY_LEN] {
        &self.signer.pubkey
    }

    pub fn create_account(
        &mut self,
        id: Uuid,
        account_code: impl Into<String>,
        account_type: AccountType,
        owner_entity_id: Option<Uuid>,
        is_producer_settlement: bool,
    ) -> &LedgerAccount {
        let acc = LedgerAccount {
            id,
            account_code: account_code.into(),
            account_type,
            owner_entity_id,
            is_producer_settlement,
            balance_cents: KesCents::ZERO,
        };
        self.accounts.entry(id).or_insert(acc)
    }

    pub fn account(&self, id: Uuid) -> Option<&LedgerAccount> {
        self.accounts.get(&id)
    }

    pub fn account_balance(&self, id: Uuid) -> Result<KesCents> {
        self.accounts
            .get(&id)
            .map(|a| a.balance_cents)
            .ok_or(LedgerError::UnknownAccount(id))
    }

    /// Global zero-sum conservation invariant across all accounts: SUM(B(a)) == 0.
    pub fn total_balance_sum_i128(&self) -> i128 {
        self.accounts
            .values()
            .map(|a| a.balance_cents.as_i64() as i128)
            .sum()
    }

    pub fn merkle_root(&self) -> Result<[u8; SHA256_LEN]> {
        self.merkle_tree.root()
    }

    pub fn merkle_len(&self) -> usize {
        self.merkle_tree.len()
    }

    pub fn audit_records(&self) -> &[AuditChainRecord] {
        &self.chain_records
    }

    pub fn merkle_tree(&self) -> &MerkleAuditTree {
        &self.merkle_tree
    }

    /// Verify every chained SHA-256 leaf hash, Ed25519 manifest signature, and Merkle root.
    pub fn verify_entire_audit_chain(&self) -> Result<()> {
        let mut expected_prev = [0u8; SHA256_LEN];
        let mut verifier_tree = MerkleAuditTree::new(self.chain_records.len().max(4))?;

        for (idx, rec) in self.chain_records.iter().enumerate() {
            let expected_seq = (idx as u64) + 1;
            if rec.seq_no != expected_seq || rec.prev_hash != expected_prev {
                return Err(LedgerError::CryptoVault(-5));
            }
            let recomputed_leaf =
                hash_audit_entry(rec.seq_no, &expected_prev, &rec.canonical_payload)?;
            if recomputed_leaf != rec.leaf_hash {
                return Err(LedgerError::CryptoVault(-5));
            }
            verify_manifest(
                ShopyManifestDomain::MerkleBatch,
                &rec.leaf_hash,
                &self.signer.pubkey,
                &rec.ed25519_sig,
            )?;
            verifier_tree.append_leaf_hash(&rec.leaf_hash)?;
            expected_prev = rec.leaf_hash;
        }

        if verifier_tree.root()? != self.merkle_tree.root()? {
            return Err(LedgerError::CryptoVault(-5));
        }
        Ok(())
    }

    /// Tamper helper for tests to prove audit verification detects historical mutations.
    pub fn tamper_record_payload_for_test(&mut self, index: usize, new_byte: u8) {
        if let Some(rec) = self.chain_records.get_mut(index) {
            if let Some(first) = rec.canonical_payload.first_mut() {
                *first ^= new_byte.max(1);
            }
        }
    }

    /// Atomically commit a balanced double-entry journal entry with idempotency protection.
    pub fn commit_journal(&mut self, req: JournalRequest) -> Result<JournalReceipt> {
        let canonical_payload = canonicalize_journal_request(&req);
        let payload_digest = sha256(&canonical_payload)?;

        if let Some(existing) = self.idempotency_log.get(&req.idempotency_key) {
            if existing.payload_digest == payload_digest {
                return Ok(existing.receipt.clone());
            } else {
                return Err(LedgerError::IdempotencyConflict(req.idempotency_key));
            }
        }

        let journal_id = Uuid::new_v4();
        if req.postings.len() < 2 {
            return Err(LedgerError::UnbalancedJournal(journal_id, 0));
        }

        let mut sum: i128 = 0;
        let mut new_balances: Vec<(Uuid, KesCents)> = Vec::with_capacity(req.postings.len());
        let mut staged: HashMap<Uuid, KesCents> = HashMap::new();

        for p in &req.postings {
            if p.amount_cents.is_zero() {
                return Err(LedgerError::ZeroPosting);
            }
            let current = match staged.get(&p.account_id) {
                Some(&b) => b,
                None => self
                    .accounts
                    .get(&p.account_id)
                    .ok_or(LedgerError::UnknownAccount(p.account_id))?
                    .balance_cents,
            };
            let updated = current.checked_add(p.amount_cents)?;
            staged.insert(p.account_id, updated);
            sum += p.amount_cents.as_i64() as i128;
        }

        if sum != 0 {
            return Err(LedgerError::UnbalancedJournal(journal_id, sum));
        }

        for (acc_id, bal) in staged {
            new_balances.push((acc_id, bal));
        }

        // Compute chained Merkle audit entry + Ed25519 signature BEFORE mutating balances
        let seq_no = (self.chain_records.len() as u64) + 1;
        let prev_hash = self.prev_leaf_hash;
        let leaf_hash = hash_audit_entry(seq_no, &prev_hash, &canonical_payload)?;
        let sig = self
            .signer
            .sign_manifest(ShopyManifestDomain::MerkleBatch, &leaf_hash)?;

        self.merkle_tree.append_leaf_hash(&leaf_hash)?;
        let merkle_root = self.merkle_tree.root()?;

        // Apply all staged balance mutations
        for (acc_id, bal) in new_balances {
            if let Some(acc) = self.accounts.get_mut(&acc_id) {
                acc.balance_cents = bal;
            }
        }

        self.prev_leaf_hash = leaf_hash;
        self.chain_records.push(AuditChainRecord {
            seq_no,
            prev_hash,
            leaf_hash,
            ed25519_sig: sig,
            canonical_payload,
        });

        let receipt = JournalReceipt {
            journal_id,
            idempotency_key: req.idempotency_key,
            seq_no,
            prev_leaf_hash: prev_hash,
            leaf_hash,
            merkle_root,
            ed25519_sig: sig,
            postings: req.postings,
        };

        self.idempotency_log.insert(
            req.idempotency_key,
            IdempotencyEntry {
                payload_digest,
                receipt: receipt.clone(),
            },
        );

        debug_assert_eq!(self.total_balance_sum_i128(), 0);
        Ok(receipt)
    }
}

fn canonicalize_journal_request(req: &JournalRequest) -> Vec<u8> {
    let mut buf = Vec::with_capacity(64 + req.postings.len() * 24);
    buf.extend_from_slice(req.idempotency_key.as_bytes());
    buf.extend_from_slice(req.reference_type.as_bytes());
    buf.extend_from_slice(req.reference_id.as_bytes());
    for p in &req.postings {
        buf.extend_from_slice(p.account_id.as_bytes());
        buf.extend_from_slice(&p.amount_cents.as_i64().to_le_bytes());
    }
    buf
}
