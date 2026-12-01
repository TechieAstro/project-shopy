//! Safe Rust wrapper around the C17 `/core/crypto_vault/` ABI (`shopy_crypto_vault.h`).

#![allow(non_camel_case_types)]

use crate::error::{LedgerError, Result};
use std::ffi::c_void;
use std::ptr::NonNull;

pub const ED25519_PUBKEY_LEN: usize = 32;
pub const ED25519_SECKEY_LEN: usize = 64;
pub const ED25519_SIG_LEN: usize = 64;
pub const SHA256_LEN: usize = 32;
pub const MERKLE_MAX_PROOF_NODES: usize = 64;

pub mod serde_sig64 {
    use serde::{Deserializer, Serializer};

    pub fn serialize<S>(bytes: &[u8; 64], s: S) -> std::result::Result<S::Ok, S::Error>
    where
        S: Serializer,
    {
        s.serialize_bytes(bytes)
    }

    pub fn deserialize<'de, D>(d: D) -> std::result::Result<[u8; 64], D::Error>
    where
        D: Deserializer<'de>,
    {
        let slice: Vec<u8> = serde::Deserialize::deserialize(d)?;
        slice
            .try_into()
            .map_err(|_| serde::de::Error::custom("expected 64-byte Ed25519 signature"))
    }
}

pub mod serde_opt_sig64 {
    use serde::{Deserializer, Serializer};

    pub fn serialize<S>(opt: &Option<[u8; 64]>, s: S) -> std::result::Result<S::Ok, S::Error>
    where
        S: Serializer,
    {
        match opt {
            Some(bytes) => s.serialize_some(bytes.as_slice()),
            None => s.serialize_none(),
        }
    }

    pub fn deserialize<'de, D>(d: D) -> std::result::Result<Option<[u8; 64]>, D::Error>
    where
        D: Deserializer<'de>,
    {
        let opt: Option<Vec<u8>> = serde::Deserialize::deserialize(d)?;
        match opt {
            Some(v) => {
                let arr: [u8; 64] = v
                    .try_into()
                    .map_err(|_| serde::de::Error::custom("expected 64-byte Ed25519 signature"))?;
                Ok(Some(arr))
            }
            None => Ok(None),
        }
    }
}

const SHOPY_CRYPTO_OK: i32 = 0;

#[repr(C)]
#[derive(Copy, Clone, Debug, Eq, PartialEq)]
pub enum ShopyManifestDomain {
    PosOfflineTx = 1,
    MerkleBatch = 2,
    B2bQrChallenge = 3,
    EdgeCvClip = 4,
    DeniLedger = 5,
}

#[repr(C)]
pub struct ShopyMerkleTree {
    _opaque: [u8; 0],
}

#[repr(C)]
#[derive(Clone, Debug)]
pub struct ShopyMerkleProof {
    pub hashes: [[u8; SHA256_LEN]; MERKLE_MAX_PROOF_NODES],
    pub node_count: usize,
}

impl Default for ShopyMerkleProof {
    fn default() -> Self {
        Self {
            hashes: [[0u8; SHA256_LEN]; MERKLE_MAX_PROOF_NODES],
            node_count: 0,
        }
    }
}

extern "C" {
    fn shopy_crypto_init() -> i32;
    fn shopy_crypto_memzero(ptr: *mut c_void, len: usize);
    fn shopy_crypto_consttime_eq(a: *const u8, b: *const u8, len: usize) -> bool;
    fn shopy_sha256(data: *const u8, data_len: usize, digest_out: *mut u8) -> i32;

    fn shopy_ed25519_keypair_from_seed(
        seed: *const u8,
        pubkey_out: *mut u8,
        seckey_out: *mut u8,
    ) -> i32;
    fn shopy_ed25519_keypair_generate(pubkey_out: *mut u8, seckey_out: *mut u8) -> i32;
    fn shopy_ed25519_sign_manifest(
        domain: ShopyManifestDomain,
        manifest: *const u8,
        manifest_len: usize,
        seckey: *const u8,
        sig_out: *mut u8,
    ) -> i32;
    fn shopy_ed25519_verify_manifest(
        domain: ShopyManifestDomain,
        manifest: *const u8,
        manifest_len: usize,
        pubkey: *const u8,
        sig: *const u8,
    ) -> i32;

    fn shopy_merkle_hash_audit_entry(
        seq_no: u64,
        prev_leaf_hash: *const u8,
        payload: *const u8,
        payload_len: usize,
        leaf_hash_out: *mut u8,
    ) -> i32;
    fn shopy_merkle_tree_create(initial_capacity: usize) -> *mut ShopyMerkleTree;
    fn shopy_merkle_tree_destroy(tree: *mut ShopyMerkleTree);
    fn shopy_merkle_tree_size(tree: *const ShopyMerkleTree) -> usize;
    fn shopy_merkle_tree_append_leaf_hash(
        tree: *mut ShopyMerkleTree,
        leaf_hash: *const u8,
        leaf_index_out: *mut usize,
    ) -> i32;
    fn shopy_merkle_tree_root(tree: *const ShopyMerkleTree, root_out: *mut u8) -> i32;
    fn shopy_merkle_tree_inclusion_proof(
        tree: *const ShopyMerkleTree,
        leaf_index: usize,
        tree_size_at_proof: usize,
        proof_out: *mut ShopyMerkleProof,
    ) -> i32;
    fn shopy_merkle_verify_inclusion(
        leaf_hash: *const u8,
        leaf_index: usize,
        tree_size: usize,
        expected_root: *const u8,
        proof: *const ShopyMerkleProof,
    ) -> i32;
    fn shopy_merkle_tree_consistency_proof(
        tree: *const ShopyMerkleTree,
        old_size: usize,
        new_size: usize,
        proof_out: *mut ShopyMerkleProof,
    ) -> i32;
    fn shopy_merkle_verify_consistency(
        old_size: usize,
        new_size: usize,
        old_root: *const u8,
        new_root: *const u8,
        proof: *const ShopyMerkleProof,
    ) -> i32;
}

fn check_rc(rc: i32) -> Result<()> {
    if rc == SHOPY_CRYPTO_OK {
        Ok(())
    } else {
        Err(LedgerError::CryptoVault(rc))
    }
}

pub fn init_crypto_vault() -> Result<()> {
    check_rc(unsafe { shopy_crypto_init() })
}

pub fn sha256(data: &[u8]) -> Result<[u8; SHA256_LEN]> {
    let mut out = [0u8; SHA256_LEN];
    check_rc(unsafe { shopy_sha256(data.as_ptr(), data.len(), out.as_mut_ptr()) })?;
    Ok(out)
}

pub fn consttime_eq(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    unsafe { shopy_crypto_consttime_eq(a.as_ptr(), b.as_ptr(), a.len()) }
}

pub fn memzero(buf: &mut [u8]) {
    unsafe {
        shopy_crypto_memzero(buf.as_mut_ptr() as *mut c_void, buf.len());
    }
}

#[derive(Clone)]
pub struct Ed25519Keypair {
    pub pubkey: [u8; ED25519_PUBKEY_LEN],
    pub seckey: [u8; ED25519_SECKEY_LEN],
}

impl Drop for Ed25519Keypair {
    fn drop(&mut self) {
        memzero(&mut self.seckey);
    }
}

impl Ed25519Keypair {
    pub fn from_seed(seed: &[u8; 32]) -> Result<Self> {
        init_crypto_vault()?;
        let mut pubkey = [0u8; ED25519_PUBKEY_LEN];
        let mut seckey = [0u8; ED25519_SECKEY_LEN];
        check_rc(unsafe {
            shopy_ed25519_keypair_from_seed(seed.as_ptr(), pubkey.as_mut_ptr(), seckey.as_mut_ptr())
        })?;
        Ok(Self { pubkey, seckey })
    }

    pub fn generate() -> Result<Self> {
        init_crypto_vault()?;
        let mut pubkey = [0u8; ED25519_PUBKEY_LEN];
        let mut seckey = [0u8; ED25519_SECKEY_LEN];
        check_rc(unsafe {
            shopy_ed25519_keypair_generate(pubkey.as_mut_ptr(), seckey.as_mut_ptr())
        })?;
        Ok(Self { pubkey, seckey })
    }

    pub fn sign_manifest(
        &self,
        domain: ShopyManifestDomain,
        manifest: &[u8],
    ) -> Result<[u8; ED25519_SIG_LEN]> {
        let mut sig = [0u8; ED25519_SIG_LEN];
        check_rc(unsafe {
            shopy_ed25519_sign_manifest(
                domain,
                manifest.as_ptr(),
                manifest.len(),
                self.seckey.as_ptr(),
                sig.as_mut_ptr(),
            )
        })?;
        Ok(sig)
    }
}

pub fn verify_manifest(
    domain: ShopyManifestDomain,
    manifest: &[u8],
    pubkey: &[u8; ED25519_PUBKEY_LEN],
    sig: &[u8; ED25519_SIG_LEN],
) -> Result<()> {
    let rc = unsafe {
        shopy_ed25519_verify_manifest(
            domain,
            manifest.as_ptr(),
            manifest.len(),
            pubkey.as_ptr(),
            sig.as_ptr(),
        )
    };
    if rc == SHOPY_CRYPTO_OK {
        Ok(())
    } else {
        Err(LedgerError::SignatureInvalid)
    }
}

pub fn hash_audit_entry(
    seq_no: u64,
    prev_leaf_hash: &[u8; SHA256_LEN],
    payload: &[u8],
) -> Result<[u8; SHA256_LEN]> {
    let mut out = [0u8; SHA256_LEN];
    check_rc(unsafe {
        shopy_merkle_hash_audit_entry(
            seq_no,
            prev_leaf_hash.as_ptr(),
            payload.as_ptr(),
            payload.len(),
            out.as_mut_ptr(),
        )
    })?;
    Ok(out)
}

/// Safe RAII wrapper around `shopy_merkle_tree_t`.
pub struct MerkleAuditTree {
    ptr: NonNull<ShopyMerkleTree>,
}

// Safety: `shopy_merkle_tree_t` holds no thread-local state; exclusive &mut access is enforced by Rust.
unsafe impl Send for MerkleAuditTree {}

impl Drop for MerkleAuditTree {
    fn drop(&mut self) {
        unsafe {
            shopy_merkle_tree_destroy(self.ptr.as_ptr());
        }
    }
}

impl MerkleAuditTree {
    pub fn new(initial_capacity: usize) -> Result<Self> {
        init_crypto_vault()?;
        let raw = unsafe { shopy_merkle_tree_create(initial_capacity) };
        let ptr = NonNull::new(raw).ok_or(LedgerError::CryptoVault(-6))?;
        Ok(Self { ptr })
    }

    pub fn len(&self) -> usize {
        unsafe { shopy_merkle_tree_size(self.ptr.as_ptr()) }
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn append_leaf_hash(&mut self, leaf_hash: &[u8; SHA256_LEN]) -> Result<usize> {
        let mut idx: usize = 0;
        check_rc(unsafe {
            shopy_merkle_tree_append_leaf_hash(
                self.ptr.as_ptr(),
                leaf_hash.as_ptr(),
                &mut idx as *mut usize,
            )
        })?;
        Ok(idx)
    }

    pub fn root(&self) -> Result<[u8; SHA256_LEN]> {
        let mut out = [0u8; SHA256_LEN];
        check_rc(unsafe { shopy_merkle_tree_root(self.ptr.as_ptr(), out.as_mut_ptr()) })?;
        Ok(out)
    }

    pub fn inclusion_proof(&self, leaf_index: usize, tree_size: usize) -> Result<ShopyMerkleProof> {
        let mut proof = ShopyMerkleProof::default();
        check_rc(unsafe {
            shopy_merkle_tree_inclusion_proof(
                self.ptr.as_ptr(),
                leaf_index,
                tree_size,
                &mut proof as *mut ShopyMerkleProof,
            )
        })?;
        Ok(proof)
    }

    pub fn verify_inclusion(
        leaf_hash: &[u8; SHA256_LEN],
        leaf_index: usize,
        tree_size: usize,
        expected_root: &[u8; SHA256_LEN],
        proof: &ShopyMerkleProof,
    ) -> Result<()> {
        check_rc(unsafe {
            shopy_merkle_verify_inclusion(
                leaf_hash.as_ptr(),
                leaf_index,
                tree_size,
                expected_root.as_ptr(),
                proof as *const ShopyMerkleProof,
            )
        })
    }

    pub fn consistency_proof(&self, old_size: usize, new_size: usize) -> Result<ShopyMerkleProof> {
        let mut proof = ShopyMerkleProof::default();
        check_rc(unsafe {
            shopy_merkle_tree_consistency_proof(
                self.ptr.as_ptr(),
                old_size,
                new_size,
                &mut proof as *mut ShopyMerkleProof,
            )
        })?;
        Ok(proof)
    }

    pub fn verify_consistency(
        old_size: usize,
        new_size: usize,
        old_root: &[u8; SHA256_LEN],
        new_root: &[u8; SHA256_LEN],
        proof: &ShopyMerkleProof,
    ) -> Result<()> {
        check_rc(unsafe {
            shopy_merkle_verify_consistency(
                old_size,
                new_size,
                old_root.as_ptr(),
                new_root.as_ptr(),
                proof as *const ShopyMerkleProof,
            )
        })
    }
}
