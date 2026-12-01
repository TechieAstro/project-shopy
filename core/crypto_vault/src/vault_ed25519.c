/**
 * @file vault_ed25519.c
 * @brief Deterministic Ed25519 key derivation and domain-separated manifest signing.
 */

#include "shopy_crypto_vault.h"

#include <sodium.h>

static void encode_u32_le(uint32_t v, uint8_t out[4])
{
    out[0] = (uint8_t)(v & 0xffu);
    out[1] = (uint8_t)((v >> 8u) & 0xffu);
    out[2] = (uint8_t)((v >> 16u) & 0xffu);
    out[3] = (uint8_t)((v >> 24u) & 0xffu);
}

static void encode_u64_le(uint64_t v, uint8_t out[8])
{
    for (size_t i = 0u; i < 8u; ++i) {
        out[i] = (uint8_t)((v >> (i * 8u)) & 0xffu);
    }
}

static bool is_valid_manifest_domain(shopy_manifest_domain_t domain)
{
    switch (domain) {
        case SHOPY_DOMAIN_POS_OFFLINE_TX:
        case SHOPY_DOMAIN_MERKLE_BATCH:
        case SHOPY_DOMAIN_B2B_QR_CHALLENGE:
        case SHOPY_DOMAIN_EDGE_CV_CLIP:
        case SHOPY_DOMAIN_DENI_LEDGER:
            return true;
        default:
            return false;
    }
}

shopy_crypto_status_t shopy_ed25519_keypair_from_seed(
    const uint8_t seed[SHOPY_ED25519_SEED_LEN],
    uint8_t pubkey_out[SHOPY_ED25519_PUBKEY_LEN],
    uint8_t seckey_out[SHOPY_ED25519_SECKEY_LEN])
{
    if (seed == NULL || pubkey_out == NULL || seckey_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }
    if (crypto_sign_ed25519_seed_keypair(pubkey_out, seckey_out, seed) != 0) {
        shopy_crypto_memzero(pubkey_out, SHOPY_ED25519_PUBKEY_LEN);
        shopy_crypto_memzero(seckey_out, SHOPY_ED25519_SECKEY_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_ed25519_keypair_generate(
    uint8_t pubkey_out[SHOPY_ED25519_PUBKEY_LEN],
    uint8_t seckey_out[SHOPY_ED25519_SECKEY_LEN])
{
    if (pubkey_out == NULL || seckey_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }
    if (crypto_sign_ed25519_keypair(pubkey_out, seckey_out) != 0) {
        shopy_crypto_memzero(pubkey_out, SHOPY_ED25519_PUBKEY_LEN);
        shopy_crypto_memzero(seckey_out, SHOPY_ED25519_SECKEY_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_ed25519_sign_detached(
    const uint8_t *msg,
    size_t msg_len,
    const uint8_t seckey[SHOPY_ED25519_SECKEY_LEN],
    uint8_t sig_out[SHOPY_ED25519_SIG_LEN])
{
    static const uint8_t k_empty = 0u;
    const uint8_t *input = NULL;
    unsigned long long sig_len = 0ULL;

    if (seckey == NULL || sig_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (msg_len > 0u && msg == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    input = (msg_len > 0u) ? msg : &k_empty;
    if (crypto_sign_ed25519_detached(
            sig_out, &sig_len, input, (unsigned long long)msg_len, seckey) != 0 ||
        sig_len != SHOPY_ED25519_SIG_LEN) {
        shopy_crypto_memzero(sig_out, SHOPY_ED25519_SIG_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_ed25519_verify_detached(
    const uint8_t *msg,
    size_t msg_len,
    const uint8_t pubkey[SHOPY_ED25519_PUBKEY_LEN],
    const uint8_t sig[SHOPY_ED25519_SIG_LEN])
{
    static const uint8_t k_empty = 0u;
    const uint8_t *input = NULL;

    if (pubkey == NULL || sig == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (msg_len > 0u && msg == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    input = (msg_len > 0u) ? msg : &k_empty;
    if (crypto_sign_ed25519_verify_detached(
            sig, input, (unsigned long long)msg_len, pubkey) != 0) {
        return SHOPY_CRYPTO_ERR_VERIFY_FAILED;
    }
    return SHOPY_CRYPTO_OK;
}

static shopy_crypto_status_t feed_manifest_state(
    crypto_sign_ed25519ph_state *state,
    shopy_manifest_domain_t domain,
    const uint8_t *manifest,
    size_t manifest_len)
{
    /* "SHOPY-MANIFEST-V1\0" (18 bytes) */
    static const uint8_t k_prefix[18] = {
        'S', 'H', 'O', 'P', 'Y', '-', 'M', 'A', 'N',
        'I', 'F', 'E', 'S', 'T', '-', 'V', '1', '\0'
    };
    static const uint8_t k_empty = 0u;
    uint8_t dom_le[4];
    uint8_t len_le[8];
    const uint8_t *body = (manifest_len > 0u) ? manifest : &k_empty;

    encode_u32_le((uint32_t)domain, dom_le);
    encode_u64_le((uint64_t)manifest_len, len_le);

    if (crypto_sign_ed25519ph_init(state) != 0 ||
        crypto_sign_ed25519ph_update(state, k_prefix, sizeof(k_prefix)) != 0 ||
        crypto_sign_ed25519ph_update(state, dom_le, sizeof(dom_le)) != 0 ||
        crypto_sign_ed25519ph_update(state, len_le, sizeof(len_le)) != 0 ||
        crypto_sign_ed25519ph_update(state, body, (unsigned long long)manifest_len) != 0) {
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_ed25519_sign_manifest(
    shopy_manifest_domain_t domain,
    const uint8_t *manifest,
    size_t manifest_len,
    const uint8_t seckey[SHOPY_ED25519_SECKEY_LEN],
    uint8_t sig_out[SHOPY_ED25519_SIG_LEN])
{
    crypto_sign_ed25519ph_state state;
    unsigned long long sig_len = 0ULL;
    shopy_crypto_status_t rc;

    if (!is_valid_manifest_domain(domain) || seckey == NULL || sig_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (manifest_len > 0u && manifest == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    rc = feed_manifest_state(&state, domain, manifest, manifest_len);
    if (rc != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(&state, sizeof(state));
        return rc;
    }

    if (crypto_sign_ed25519ph_final_create(&state, sig_out, &sig_len, seckey) != 0 ||
        sig_len != SHOPY_ED25519_SIG_LEN) {
        shopy_crypto_memzero(&state, sizeof(state));
        shopy_crypto_memzero(sig_out, SHOPY_ED25519_SIG_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    shopy_crypto_memzero(&state, sizeof(state));
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_ed25519_verify_manifest(
    shopy_manifest_domain_t domain,
    const uint8_t *manifest,
    size_t manifest_len,
    const uint8_t pubkey[SHOPY_ED25519_PUBKEY_LEN],
    const uint8_t sig[SHOPY_ED25519_SIG_LEN])
{
    crypto_sign_ed25519ph_state state;
    shopy_crypto_status_t rc;

    if (!is_valid_manifest_domain(domain) || pubkey == NULL || sig == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (manifest_len > 0u && manifest == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    rc = feed_manifest_state(&state, domain, manifest, manifest_len);
    if (rc != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(&state, sizeof(state));
        return rc;
    }

    if (crypto_sign_ed25519ph_final_verify(&state, sig, pubkey) != 0) {
        shopy_crypto_memzero(&state, sizeof(state));
        return SHOPY_CRYPTO_ERR_VERIFY_FAILED;
    }

    shopy_crypto_memzero(&state, sizeof(state));
    return SHOPY_CRYPTO_OK;
}
