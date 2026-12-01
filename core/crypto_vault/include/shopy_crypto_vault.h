/**
 * @file shopy_crypto_vault.h
 * @brief Project SHOPY Cryptographic Vault C17 ABI (Phase 2A).
 *
 * Exposes deterministic Ed25519 manifest signing, AES-256-GCM and
 * ChaCha20-Poly1305 authenticated encryption, Argon2id key derivation,
 * and SHA-256 append-only Merkle audit logs with RFC 9162 inclusion and
 * consistency proof generation/verification.
 *
 * Designed for direct linkage from Rust FFI and Android JNI via extern "C".
 */

#ifndef SHOPY_CRYPTO_VAULT_H
#define SHOPY_CRYPTO_VAULT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
#  define SHOPY_CRYPTO_API __declspec(dllexport)
#elif defined(__GNUC__) && __GNUC__ >= 4
#  define SHOPY_CRYPTO_API __attribute__((visibility("default")))
#else
#  define SHOPY_CRYPTO_API
#endif

/** Cryptographic primitive sizes (bytes). */
enum {
    SHOPY_ED25519_SEED_LEN   = 32u,
    SHOPY_ED25519_PUBKEY_LEN = 32u,
    SHOPY_ED25519_SECKEY_LEN = 64u,
    SHOPY_ED25519_SIG_LEN    = 64u,

    SHOPY_AEAD_KEY_LEN       = 32u,
    SHOPY_AEAD_NONCE_LEN     = 12u,
    SHOPY_AEAD_TAG_LEN       = 16u,

    SHOPY_ARGON2ID_SALT_LEN  = 16u,
    SHOPY_ARGON2ID_MIN_KEY_LEN = 16u,
    SHOPY_ARGON2ID_MAX_KEY_LEN = 64u,

    SHOPY_SHA256_LEN         = 32u,
    SHOPY_MERKLE_MAX_PROOF_NODES = 64u
};

/** Production Argon2id parameters (STRIDE SEC-STRIDE-001: >= 64 MiB, t >= 3). */
#define SHOPY_ARGON2ID_OPSLIMIT_PROD ((uint64_t)3u)
#define SHOPY_ARGON2ID_MEMLIMIT_PROD ((size_t)(64u * 1024u * 1024u))

/** Status codes returned by all crypto_vault functions. */
typedef enum shopy_crypto_status {
    SHOPY_CRYPTO_OK                 =  0,
    SHOPY_CRYPTO_ERR_INVALID_ARG    = -1,
    SHOPY_CRYPTO_ERR_INIT           = -2,
    SHOPY_CRYPTO_ERR_BUFFER_TOO_SMALL = -3,
    SHOPY_CRYPTO_ERR_AUTH_FAILED    = -4,
    SHOPY_CRYPTO_ERR_VERIFY_FAILED  = -5,
    SHOPY_CRYPTO_ERR_OUT_OF_MEMORY  = -6,
    SHOPY_CRYPTO_ERR_INTERNAL       = -7,
    SHOPY_CRYPTO_ERR_OVERFLOW       = -8,
    SHOPY_CRYPTO_ERR_INVALID_PROOF  = -9
} shopy_crypto_status_t;

/** Manifest domain tags for domain-separated Ed25519 signing. */
typedef enum shopy_manifest_domain {
    SHOPY_DOMAIN_POS_OFFLINE_TX   = 1u,
    SHOPY_DOMAIN_MERKLE_BATCH     = 2u,
    SHOPY_DOMAIN_B2B_QR_CHALLENGE = 3u,
    SHOPY_DOMAIN_EDGE_CV_CLIP     = 4u,
    SHOPY_DOMAIN_DENI_LEDGER      = 5u
} shopy_manifest_domain_t;

/** Opaque append-only SHA-256 Merkle tree handle. */
typedef struct shopy_merkle_tree shopy_merkle_tree_t;

/** Fixed-capacity Merkle proof container (zero dynamic allocation). */
typedef struct shopy_merkle_proof {
    uint8_t hashes[SHOPY_MERKLE_MAX_PROOF_NODES][SHOPY_SHA256_LEN];
    size_t  node_count;
} shopy_merkle_proof_t;

/* --------------------------------------------------------------------------
 * Initialization, Randomness, and Constant-Time Memory Primitives
 * -------------------------------------------------------------------------- */

/**
 * @brief Initialize underlying cryptographic backends (idempotent, thread-safe).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_crypto_init(void);

/**
 * @brief Securely zero sensitive memory without compiler dead-store elimination.
 */
SHOPY_CRYPTO_API void shopy_crypto_memzero(void *ptr, size_t len);

/**
 * @brief Constant-time byte comparison. Returns true iff a[0..len) == b[0..len).
 */
SHOPY_CRYPTO_API bool shopy_crypto_consttime_eq(
    const uint8_t *a,
    const uint8_t *b,
    size_t len);

/**
 * @brief Fill buffer with cryptographically secure random bytes.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_crypto_random_bytes(
    uint8_t *out,
    size_t len);

/**
 * @brief Compute SHA-256 digest of input bytes using OpenSSL EVP.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_sha256(
    const uint8_t *data,
    size_t data_len,
    uint8_t digest_out[SHOPY_SHA256_LEN]);

/* --------------------------------------------------------------------------
 * Deterministic Ed25519 Manifest Signing (libsodium RFC 8032)
 * -------------------------------------------------------------------------- */

/**
 * @brief Deterministically derive an Ed25519 keypair from a 32-byte seed.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_keypair_from_seed(
    const uint8_t seed[SHOPY_ED25519_SEED_LEN],
    uint8_t pubkey_out[SHOPY_ED25519_PUBKEY_LEN],
    uint8_t seckey_out[SHOPY_ED25519_SECKEY_LEN]);

/**
 * @brief Generate a fresh random Ed25519 keypair.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_keypair_generate(
    uint8_t pubkey_out[SHOPY_ED25519_PUBKEY_LEN],
    uint8_t seckey_out[SHOPY_ED25519_SECKEY_LEN]);

/**
 * @brief Sign raw bytes deterministically using pure RFC 8032 Ed25519.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_sign_detached(
    const uint8_t *msg,
    size_t msg_len,
    const uint8_t seckey[SHOPY_ED25519_SECKEY_LEN],
    uint8_t sig_out[SHOPY_ED25519_SIG_LEN]);

/**
 * @brief Verify a pure RFC 8032 Ed25519 detached signature.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_verify_detached(
    const uint8_t *msg,
    size_t msg_len,
    const uint8_t pubkey[SHOPY_ED25519_PUBKEY_LEN],
    const uint8_t sig[SHOPY_ED25519_SIG_LEN]);

/**
 * @brief Deterministically sign a SHOPY manifest with explicit domain separation.
 *
 * Signs: "SHOPY-MANIFEST-V1\0" || le32(domain) || le64(manifest_len) || manifest.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_sign_manifest(
    shopy_manifest_domain_t domain,
    const uint8_t *manifest,
    size_t manifest_len,
    const uint8_t seckey[SHOPY_ED25519_SECKEY_LEN],
    uint8_t sig_out[SHOPY_ED25519_SIG_LEN]);

/**
 * @brief Verify a domain-separated SHOPY manifest signature.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_ed25519_verify_manifest(
    shopy_manifest_domain_t domain,
    const uint8_t *manifest,
    size_t manifest_len,
    const uint8_t pubkey[SHOPY_ED25519_PUBKEY_LEN],
    const uint8_t sig[SHOPY_ED25519_SIG_LEN]);

/* --------------------------------------------------------------------------
 * Authenticated Encryption (AES-256-GCM via OpenSSL, ChaCha20-Poly1305 via libsodium)
 * -------------------------------------------------------------------------- */

/**
 * @brief Encrypt and authenticate using AES-256-GCM (96-bit nonce, 128-bit detached tag).
 *        Supports empty plaintext (plaintext_len == 0) for AAD-only authentication.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_aes256gcm_encrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *plaintext,
    size_t plaintext_len,
    uint8_t *ciphertext_out,
    uint8_t tag_out[SHOPY_AEAD_TAG_LEN]);

/**
 * @brief Decrypt and verify AES-256-GCM ciphertext. Zeroes plaintext_out on failure.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_aes256gcm_decrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *ciphertext,
    size_t ciphertext_len,
    const uint8_t tag[SHOPY_AEAD_TAG_LEN],
    uint8_t *plaintext_out);

/**
 * @brief Encrypt and authenticate using IETF ChaCha20-Poly1305 (RFC 8439, 96-bit nonce).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_chacha20poly1305_encrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *plaintext,
    size_t plaintext_len,
    uint8_t *ciphertext_out,
    uint8_t tag_out[SHOPY_AEAD_TAG_LEN]);

/**
 * @brief Decrypt and verify IETF ChaCha20-Poly1305 ciphertext. Zeroes plaintext_out on failure.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_chacha20poly1305_decrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *ciphertext,
    size_t ciphertext_len,
    const uint8_t tag[SHOPY_AEAD_TAG_LEN],
    uint8_t *plaintext_out);

/* --------------------------------------------------------------------------
 * Argon2id Key Derivation (libsodium)
 * -------------------------------------------------------------------------- */

/**
 * @brief Derive a cryptographic key from a password/PIN using Argon2id.
 *
 * @param password       Input secret bytes (may be non-NUL-terminated).
 * @param password_len   Length of password in bytes.
 * @param salt           16-byte unique random salt.
 * @param opslimit       Iteration count (>= crypto_pwhash_argon2id_OPSLIMIT_MIN).
 * @param memlimit_bytes Memory cost in bytes (>= crypto_pwhash_argon2id_MEMLIMIT_MIN).
 * @param key_out        Destination buffer for derived key.
 * @param key_len        Desired key length in [16, 64] bytes.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_argon2id_derive_key(
    const uint8_t *password,
    size_t password_len,
    const uint8_t salt[SHOPY_ARGON2ID_SALT_LEN],
    uint64_t opslimit,
    size_t memlimit_bytes,
    uint8_t *key_out,
    size_t key_len);

/* --------------------------------------------------------------------------
 * SHA-256 Append-Only Merkle Audit Tree (RFC 9162 Domain Separation)
 * -------------------------------------------------------------------------- */

/**
 * @brief Compute RFC 9162 domain-separated leaf hash: SHA256(0x00 || payload).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_hash_leaf(
    const uint8_t *payload,
    size_t payload_len,
    uint8_t leaf_hash_out[SHOPY_SHA256_LEN]);

/**
 * @brief Compute chained audit leaf hash per MATH-double-entry-escrow:
 *        SHA256(0x00 || le64(seq_no) || prev_leaf_hash[32] || payload).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_hash_audit_entry(
    uint64_t seq_no,
    const uint8_t prev_leaf_hash[SHOPY_SHA256_LEN],
    const uint8_t *payload,
    size_t payload_len,
    uint8_t leaf_hash_out[SHOPY_SHA256_LEN]);

/**
 * @brief Compute RFC 9162 internal node hash: SHA256(0x01 || left[32] || right[32]).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_hash_node(
    const uint8_t left[SHOPY_SHA256_LEN],
    const uint8_t right[SHOPY_SHA256_LEN],
    uint8_t node_hash_out[SHOPY_SHA256_LEN]);

/**
 * @brief Allocate a new append-only SHA-256 Merkle tree.
 */
SHOPY_CRYPTO_API shopy_merkle_tree_t *shopy_merkle_tree_create(size_t initial_capacity);

/**
 * @brief Destroy and securely wipe a Merkle tree handle.
 */
SHOPY_CRYPTO_API void shopy_merkle_tree_destroy(shopy_merkle_tree_t *tree);

/**
 * @brief Return the number of leaves appended to the tree.
 */
SHOPY_CRYPTO_API size_t shopy_merkle_tree_size(const shopy_merkle_tree_t *tree);

/**
 * @brief Append raw payload bytes (hashed internally with 0x00 domain tag).
 *        If leaf_index_out != NULL, receives the 0-based index of the new leaf.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_append_payload(
    shopy_merkle_tree_t *tree,
    const uint8_t *payload,
    size_t payload_len,
    size_t *leaf_index_out);

/**
 * @brief Append a pre-computed 32-byte leaf hash (e.g., from shopy_merkle_hash_audit_entry).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_append_leaf_hash(
    shopy_merkle_tree_t *tree,
    const uint8_t leaf_hash[SHOPY_SHA256_LEN],
    size_t *leaf_index_out);

/**
 * @brief Compute the current Merkle Tree Head (root hash) for the entire tree.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_root(
    const shopy_merkle_tree_t *tree,
    uint8_t root_out[SHOPY_SHA256_LEN]);

/**
 * @brief Compute the Merkle Tree Head (root hash) for the historical prefix [0..prefix_size).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_root_at_size(
    const shopy_merkle_tree_t *tree,
    size_t prefix_size,
    uint8_t root_out[SHOPY_SHA256_LEN]);

/**
 * @brief Generate a cryptographic inclusion proof for leaf_index in prefix [0..tree_size_at_proof).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_inclusion_proof(
    const shopy_merkle_tree_t *tree,
    size_t leaf_index,
    size_t tree_size_at_proof,
    shopy_merkle_proof_t *proof_out);

/**
 * @brief Verify a Merkle inclusion proof against an expected root hash.
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_verify_inclusion(
    const uint8_t leaf_hash[SHOPY_SHA256_LEN],
    size_t leaf_index,
    size_t tree_size,
    const uint8_t expected_root[SHOPY_SHA256_LEN],
    const shopy_merkle_proof_t *proof);

/**
 * @brief Generate a cryptographic consistency proof between old_size and new_size (1 <= old_size <= new_size).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_tree_consistency_proof(
    const shopy_merkle_tree_t *tree,
    size_t old_size,
    size_t new_size,
    shopy_merkle_proof_t *proof_out);

/**
 * @brief Verify an append-only consistency proof between old_root (at old_size) and new_root (at new_size).
 */
SHOPY_CRYPTO_API shopy_crypto_status_t shopy_merkle_verify_consistency(
    size_t old_size,
    size_t new_size,
    const uint8_t old_root[SHOPY_SHA256_LEN],
    const uint8_t new_root[SHOPY_SHA256_LEN],
    const shopy_merkle_proof_t *proof);

#ifdef __cplusplus
}
#endif

#endif /* SHOPY_CRYPTO_VAULT_H */
