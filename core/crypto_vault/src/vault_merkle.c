/**
 * @file vault_merkle.c
 * @brief Append-only SHA-256 Merkle audit log with RFC 9162 inclusion and consistency proofs.
 */

#include "shopy_crypto_vault.h"

#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>

#define MERKLE_MAX_LEVELS 64u
#define MERKLE_DEFAULT_CAP 64u

struct shopy_merkle_tree {
    uint8_t (*levels[MERKLE_MAX_LEVELS])[SHOPY_SHA256_LEN];
    size_t counts[MERKLE_MAX_LEVELS];
    size_t caps[MERKLE_MAX_LEVELS];
};

static void encode_u64_le(uint64_t v, uint8_t out[8])
{
    for (size_t i = 0u; i < 8u; ++i) {
        out[i] = (uint8_t)((v >> (i * 8u)) & 0xffu);
    }
}

static size_t largest_pow2_lt(size_t n)
{
    /* Precondition: n > 1 */
    size_t k = 1u;
    while ((k << 1u) < n && (k << 1u) > k) {
        k <<= 1u;
    }
    return k;
}

static unsigned int exact_log2_pow2(size_t p)
{
    unsigned int h = 0u;
    while (p > 1u) {
        p >>= 1u;
        ++h;
    }
    return h;
}

shopy_crypto_status_t shopy_merkle_hash_leaf(
    const uint8_t *payload,
    size_t payload_len,
    uint8_t leaf_hash_out[SHOPY_SHA256_LEN])
{
    static const uint8_t k_tag = 0x00u;
    static const uint8_t k_empty = 0u;
    const uint8_t *body = NULL;
    EVP_MD_CTX *ctx = NULL;
    unsigned int out_len = 0u;

    if (leaf_hash_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (payload_len > 0u && payload == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    body = (payload_len > 0u) ? payload : &k_empty;
    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, &k_tag, 1u) != 1 ||
        EVP_DigestUpdate(ctx, body, payload_len) != 1 ||
        EVP_DigestFinal_ex(ctx, leaf_hash_out, &out_len) != 1 ||
        out_len != SHOPY_SHA256_LEN) {
        EVP_MD_CTX_free(ctx);
        shopy_crypto_memzero(leaf_hash_out, SHOPY_SHA256_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    EVP_MD_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_merkle_hash_audit_entry(
    uint64_t seq_no,
    const uint8_t prev_leaf_hash[SHOPY_SHA256_LEN],
    const uint8_t *payload,
    size_t payload_len,
    uint8_t leaf_hash_out[SHOPY_SHA256_LEN])
{
    static const uint8_t k_tag = 0x00u;
    static const uint8_t k_empty = 0u;
    const uint8_t *body = NULL;
    uint8_t seq_le[8];
    EVP_MD_CTX *ctx = NULL;
    unsigned int out_len = 0u;

    if (prev_leaf_hash == NULL || leaf_hash_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (payload_len > 0u && payload == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    encode_u64_le(seq_no, seq_le);
    body = (payload_len > 0u) ? payload : &k_empty;

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, &k_tag, 1u) != 1 ||
        EVP_DigestUpdate(ctx, seq_le, sizeof(seq_le)) != 1 ||
        EVP_DigestUpdate(ctx, prev_leaf_hash, SHOPY_SHA256_LEN) != 1 ||
        EVP_DigestUpdate(ctx, body, payload_len) != 1 ||
        EVP_DigestFinal_ex(ctx, leaf_hash_out, &out_len) != 1 ||
        out_len != SHOPY_SHA256_LEN) {
        EVP_MD_CTX_free(ctx);
        shopy_crypto_memzero(leaf_hash_out, SHOPY_SHA256_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    EVP_MD_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_merkle_hash_node(
    const uint8_t left[SHOPY_SHA256_LEN],
    const uint8_t right[SHOPY_SHA256_LEN],
    uint8_t node_hash_out[SHOPY_SHA256_LEN])
{
    static const uint8_t k_tag = 0x01u;
    EVP_MD_CTX *ctx = NULL;
    unsigned int out_len = 0u;

    if (left == NULL || right == NULL || node_hash_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, &k_tag, 1u) != 1 ||
        EVP_DigestUpdate(ctx, left, SHOPY_SHA256_LEN) != 1 ||
        EVP_DigestUpdate(ctx, right, SHOPY_SHA256_LEN) != 1 ||
        EVP_DigestFinal_ex(ctx, node_hash_out, &out_len) != 1 ||
        out_len != SHOPY_SHA256_LEN) {
        EVP_MD_CTX_free(ctx);
        shopy_crypto_memzero(node_hash_out, SHOPY_SHA256_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    EVP_MD_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}

static shopy_crypto_status_t ensure_level_cap(
    shopy_merkle_tree_t *tree,
    size_t level,
    size_t min_cap)
{
    size_t new_cap;
    size_t alloc_bytes;
    uint8_t (*new_buf)[SHOPY_SHA256_LEN];

    if (tree->caps[level] >= min_cap) {
        return SHOPY_CRYPTO_OK;
    }

    new_cap = (tree->caps[level] == 0u) ? MERKLE_DEFAULT_CAP : tree->caps[level];
    while (new_cap < min_cap) {
        if (new_cap > SIZE_MAX / 2u) {
            return SHOPY_CRYPTO_ERR_OVERFLOW;
        }
        new_cap *= 2u;
    }

    if (new_cap > SIZE_MAX / SHOPY_SHA256_LEN) {
        return SHOPY_CRYPTO_ERR_OVERFLOW;
    }
    alloc_bytes = new_cap * SHOPY_SHA256_LEN;

    new_buf = (uint8_t (*)[SHOPY_SHA256_LEN])malloc(alloc_bytes);
    if (new_buf == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (tree->levels[level] != NULL) {
        if (tree->counts[level] > 0u) {
            memcpy(new_buf, tree->levels[level], tree->counts[level] * SHOPY_SHA256_LEN);
        }
        shopy_crypto_memzero(tree->levels[level], tree->caps[level] * SHOPY_SHA256_LEN);
        free(tree->levels[level]);
    }

    tree->levels[level] = new_buf;
    tree->caps[level] = new_cap;
    return SHOPY_CRYPTO_OK;
}

shopy_merkle_tree_t *shopy_merkle_tree_create(size_t initial_capacity)
{
    shopy_merkle_tree_t *tree = (shopy_merkle_tree_t *)calloc(1u, sizeof(*tree));
    if (tree == NULL) {
        return NULL;
    }

    if (initial_capacity > 0u) {
        if (ensure_level_cap(tree, 0u, initial_capacity) != SHOPY_CRYPTO_OK) {
            shopy_merkle_tree_destroy(tree);
            return NULL;
        }
    }
    return tree;
}

void shopy_merkle_tree_destroy(shopy_merkle_tree_t *tree)
{
    if (tree == NULL) {
        return;
    }
    for (size_t h = 0u; h < MERKLE_MAX_LEVELS; ++h) {
        if (tree->levels[h] != NULL) {
            shopy_crypto_memzero(tree->levels[h], tree->caps[h] * SHOPY_SHA256_LEN);
            free(tree->levels[h]);
            tree->levels[h] = NULL;
        }
    }
    shopy_crypto_memzero(tree, sizeof(*tree));
    free(tree);
}

size_t shopy_merkle_tree_size(const shopy_merkle_tree_t *tree)
{
    if (tree == NULL) {
        return 0u;
    }
    return tree->counts[0];
}

shopy_crypto_status_t shopy_merkle_tree_append_leaf_hash(
    shopy_merkle_tree_t *tree,
    const uint8_t leaf_hash[SHOPY_SHA256_LEN],
    size_t *leaf_index_out)
{
    size_t idx;
    shopy_crypto_status_t rc;

    if (tree == NULL || leaf_hash == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (tree->counts[0] == SIZE_MAX) {
        return SHOPY_CRYPTO_ERR_OVERFLOW;
    }

    idx = tree->counts[0];
    rc = ensure_level_cap(tree, 0u, idx + 1u);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }

    memcpy(tree->levels[0][idx], leaf_hash, SHOPY_SHA256_LEN);
    tree->counts[0] = idx + 1u;

    for (size_t h = 0u; h + 1u < MERKLE_MAX_LEVELS; ++h) {
        size_t n = tree->counts[h];
        if (n >= 2u && (n & 1u) == 0u) {
            uint8_t node[SHOPY_SHA256_LEN];
            size_t parent_idx = tree->counts[h + 1u];

            rc = ensure_level_cap(tree, h + 1u, parent_idx + 1u);
            if (rc != SHOPY_CRYPTO_OK) {
                /* Rollback leaf count on level allocation failure */
                tree->counts[0] = idx;
                for (size_t rh = 1u; rh <= h; ++rh) {
                    tree->counts[rh] -= 1u;
                }
                return rc;
            }

            rc = shopy_merkle_hash_node(
                tree->levels[h][n - 2u], tree->levels[h][n - 1u], node);
            if (rc != SHOPY_CRYPTO_OK) {
                tree->counts[0] = idx;
                for (size_t rh = 1u; rh <= h; ++rh) {
                    tree->counts[rh] -= 1u;
                }
                return rc;
            }

            memcpy(tree->levels[h + 1u][parent_idx], node, SHOPY_SHA256_LEN);
            tree->counts[h + 1u] = parent_idx + 1u;
        } else {
            break;
        }
    }

    if (leaf_index_out != NULL) {
        *leaf_index_out = idx;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_merkle_tree_append_payload(
    shopy_merkle_tree_t *tree,
    const uint8_t *payload,
    size_t payload_len,
    size_t *leaf_index_out)
{
    uint8_t leaf_hash[SHOPY_SHA256_LEN];
    shopy_crypto_status_t rc;

    if (tree == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (payload_len > 0u && payload == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    rc = shopy_merkle_hash_leaf(payload, payload_len, leaf_hash);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }

    return shopy_merkle_tree_append_leaf_hash(tree, leaf_hash, leaf_index_out);
}

static shopy_crypto_status_t mth_range(
    const shopy_merkle_tree_t *tree,
    size_t offset,
    size_t len,
    uint8_t out_hash[SHOPY_SHA256_LEN])
{
    if (len == 0u) {
        return shopy_sha256(NULL, 0u, out_hash);
    }
    if (len == 1u) {
        memcpy(out_hash, tree->levels[0][offset], SHOPY_SHA256_LEN);
        return SHOPY_CRYPTO_OK;
    }
    if ((len & (len - 1u)) == 0u && (offset & (len - 1u)) == 0u) {
        unsigned int h = exact_log2_pow2(len);
        if (h < MERKLE_MAX_LEVELS && (offset >> h) < tree->counts[h]) {
            memcpy(out_hash, tree->levels[h][offset >> h], SHOPY_SHA256_LEN);
            return SHOPY_CRYPTO_OK;
        }
    }

    size_t k = largest_pow2_lt(len);
    uint8_t left[SHOPY_SHA256_LEN];
    uint8_t right[SHOPY_SHA256_LEN];
    shopy_crypto_status_t rc;

    rc = mth_range(tree, offset, k, left);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    rc = mth_range(tree, offset + k, len - k, right);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    return shopy_merkle_hash_node(left, right, out_hash);
}

shopy_crypto_status_t shopy_merkle_tree_root_at_size(
    const shopy_merkle_tree_t *tree,
    size_t prefix_size,
    uint8_t root_out[SHOPY_SHA256_LEN])
{
    if (tree == NULL || root_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (prefix_size > tree->counts[0]) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    return mth_range(tree, 0u, prefix_size, root_out);
}

shopy_crypto_status_t shopy_merkle_tree_root(
    const shopy_merkle_tree_t *tree,
    uint8_t root_out[SHOPY_SHA256_LEN])
{
    if (tree == NULL || root_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    return mth_range(tree, 0u, tree->counts[0], root_out);
}

static shopy_crypto_status_t build_inclusion_path(
    const shopy_merkle_tree_t *tree,
    size_t leaf_index,
    size_t offset,
    size_t len,
    shopy_merkle_proof_t *proof)
{
    if (len <= 1u) {
        return SHOPY_CRYPTO_OK;
    }

    size_t k = largest_pow2_lt(len);
    shopy_crypto_status_t rc;
    size_t sib_offset;
    size_t sib_len;

    if (leaf_index < k) {
        rc = build_inclusion_path(tree, leaf_index, offset, k, proof);
        sib_offset = offset + k;
        sib_len = len - k;
    } else {
        rc = build_inclusion_path(tree, leaf_index - k, offset + k, len - k, proof);
        sib_offset = offset;
        sib_len = k;
    }

    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    if (proof->node_count >= SHOPY_MERKLE_MAX_PROOF_NODES) {
        return SHOPY_CRYPTO_ERR_BUFFER_TOO_SMALL;
    }

    rc = mth_range(tree, sib_offset, sib_len, proof->hashes[proof->node_count]);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    proof->node_count += 1u;
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_merkle_tree_inclusion_proof(
    const shopy_merkle_tree_t *tree,
    size_t leaf_index,
    size_t tree_size_at_proof,
    shopy_merkle_proof_t *proof_out)
{
    if (tree == NULL || proof_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (tree_size_at_proof == 0u || tree_size_at_proof > tree->counts[0]) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (leaf_index >= tree_size_at_proof) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    memset(proof_out, 0, sizeof(*proof_out));
    return build_inclusion_path(tree, leaf_index, 0u, tree_size_at_proof, proof_out);
}

shopy_crypto_status_t shopy_merkle_verify_inclusion(
    const uint8_t leaf_hash[SHOPY_SHA256_LEN],
    size_t leaf_index,
    size_t tree_size,
    const uint8_t expected_root[SHOPY_SHA256_LEN],
    const shopy_merkle_proof_t *proof)
{
    uint8_t r[SHOPY_SHA256_LEN];
    size_t fn;
    size_t sn;

    if (leaf_hash == NULL || expected_root == NULL || proof == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (tree_size == 0u || leaf_index >= tree_size) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (proof->node_count > SHOPY_MERKLE_MAX_PROOF_NODES) {
        return SHOPY_CRYPTO_ERR_INVALID_PROOF;
    }

    memcpy(r, leaf_hash, SHOPY_SHA256_LEN);
    fn = leaf_index;
    sn = tree_size - 1u;

    for (size_t i = 0u; i < proof->node_count; ++i) {
        shopy_crypto_status_t rc;
        uint8_t next[SHOPY_SHA256_LEN];

        if (sn == 0u) {
            return SHOPY_CRYPTO_ERR_INVALID_PROOF;
        }
        if ((fn & 1u) == 1u || fn == sn) {
            rc = shopy_merkle_hash_node(proof->hashes[i], r, next);
            if (rc != SHOPY_CRYPTO_OK) {
                return rc;
            }
            if ((fn & 1u) == 0u) {
                while (fn != 0u && (fn & 1u) == 0u) {
                    fn >>= 1u;
                    sn >>= 1u;
                }
            }
        } else {
            rc = shopy_merkle_hash_node(r, proof->hashes[i], next);
            if (rc != SHOPY_CRYPTO_OK) {
                return rc;
            }
        }
        memcpy(r, next, SHOPY_SHA256_LEN);
        fn >>= 1u;
        sn >>= 1u;
    }

    if (sn != 0u || !shopy_crypto_consttime_eq(r, expected_root, SHOPY_SHA256_LEN)) {
        return SHOPY_CRYPTO_ERR_VERIFY_FAILED;
    }
    return SHOPY_CRYPTO_OK;
}

static shopy_crypto_status_t build_consistency_subproof(
    const shopy_merkle_tree_t *tree,
    size_t m,
    size_t offset,
    size_t n,
    bool start_from_old_root,
    shopy_merkle_proof_t *proof)
{
    if (m == n) {
        if (start_from_old_root) {
            return SHOPY_CRYPTO_OK;
        }
        if (proof->node_count >= SHOPY_MERKLE_MAX_PROOF_NODES) {
            return SHOPY_CRYPTO_ERR_BUFFER_TOO_SMALL;
        }
        shopy_crypto_status_t rc = mth_range(
            tree, offset, n, proof->hashes[proof->node_count]);
        if (rc != SHOPY_CRYPTO_OK) {
            return rc;
        }
        proof->node_count += 1u;
        return SHOPY_CRYPTO_OK;
    }

    size_t k = largest_pow2_lt(n);
    shopy_crypto_status_t rc;
    size_t sib_offset;
    size_t sib_len;

    if (m <= k) {
        rc = build_consistency_subproof(
            tree, m, offset, k, start_from_old_root, proof);
        sib_offset = offset + k;
        sib_len = n - k;
    } else {
        rc = build_consistency_subproof(
            tree, m - k, offset + k, n - k, false, proof);
        sib_offset = offset;
        sib_len = k;
    }

    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    if (proof->node_count >= SHOPY_MERKLE_MAX_PROOF_NODES) {
        return SHOPY_CRYPTO_ERR_BUFFER_TOO_SMALL;
    }

    rc = mth_range(tree, sib_offset, sib_len, proof->hashes[proof->node_count]);
    if (rc != SHOPY_CRYPTO_OK) {
        return rc;
    }
    proof->node_count += 1u;
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_merkle_tree_consistency_proof(
    const shopy_merkle_tree_t *tree,
    size_t old_size,
    size_t new_size,
    shopy_merkle_proof_t *proof_out)
{
    if (tree == NULL || proof_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (old_size == 0u || old_size > new_size || new_size > tree->counts[0]) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    memset(proof_out, 0, sizeof(*proof_out));
    return build_consistency_subproof(tree, old_size, 0u, new_size, true, proof_out);
}

shopy_crypto_status_t shopy_merkle_verify_consistency(
    size_t old_size,
    size_t new_size,
    const uint8_t old_root[SHOPY_SHA256_LEN],
    const uint8_t new_root[SHOPY_SHA256_LEN],
    const shopy_merkle_proof_t *proof)
{
    uint8_t fr[SHOPY_SHA256_LEN];
    uint8_t sr[SHOPY_SHA256_LEN];
    size_t fn;
    size_t sn;
    size_t idx = 0u;

    if (old_root == NULL || new_root == NULL || proof == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (old_size == 0u || old_size > new_size) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (proof->node_count > SHOPY_MERKLE_MAX_PROOF_NODES) {
        return SHOPY_CRYPTO_ERR_INVALID_PROOF;
    }

    if (old_size == new_size) {
        if (proof->node_count != 0u) {
            return SHOPY_CRYPTO_ERR_INVALID_PROOF;
        }
        return shopy_crypto_consttime_eq(old_root, new_root, SHOPY_SHA256_LEN)
            ? SHOPY_CRYPTO_OK
            : SHOPY_CRYPTO_ERR_VERIFY_FAILED;
    }

    if (proof->node_count == 0u) {
        return SHOPY_CRYPTO_ERR_INVALID_PROOF;
    }

    fn = old_size - 1u;
    sn = new_size - 1u;
    while ((fn & 1u) == 1u) {
        fn >>= 1u;
        sn >>= 1u;
    }

    if (fn == 0u) {
        memcpy(fr, old_root, SHOPY_SHA256_LEN);
        memcpy(sr, old_root, SHOPY_SHA256_LEN);
        idx = 0u;
    } else {
        memcpy(fr, proof->hashes[0], SHOPY_SHA256_LEN);
        memcpy(sr, proof->hashes[0], SHOPY_SHA256_LEN);
        idx = 1u;
    }

    for (size_t i = idx; i < proof->node_count; ++i) {
        shopy_crypto_status_t rc;
        uint8_t next_fr[SHOPY_SHA256_LEN];
        uint8_t next_sr[SHOPY_SHA256_LEN];

        if (sn == 0u) {
            return SHOPY_CRYPTO_ERR_INVALID_PROOF;
        }
        if ((fn & 1u) == 1u || fn == sn) {
            rc = shopy_merkle_hash_node(proof->hashes[i], fr, next_fr);
            if (rc != SHOPY_CRYPTO_OK) {
                return rc;
            }
            rc = shopy_merkle_hash_node(proof->hashes[i], sr, next_sr);
            if (rc != SHOPY_CRYPTO_OK) {
                return rc;
            }
            memcpy(fr, next_fr, SHOPY_SHA256_LEN);
            memcpy(sr, next_sr, SHOPY_SHA256_LEN);

            if ((fn & 1u) == 0u) {
                while (fn != 0u && (fn & 1u) == 0u) {
                    fn >>= 1u;
                    sn >>= 1u;
                }
            }
        } else {
            rc = shopy_merkle_hash_node(sr, proof->hashes[i], next_sr);
            if (rc != SHOPY_CRYPTO_OK) {
                return rc;
            }
            memcpy(sr, next_sr, SHOPY_SHA256_LEN);
        }
        fn >>= 1u;
        sn >>= 1u;
    }

    if (sn != 0u ||
        !shopy_crypto_consttime_eq(fr, old_root, SHOPY_SHA256_LEN) ||
        !shopy_crypto_consttime_eq(sr, new_root, SHOPY_SHA256_LEN)) {
        return SHOPY_CRYPTO_ERR_VERIFY_FAILED;
    }
    return SHOPY_CRYPTO_OK;
}
