/**
 * @file vault_init.c
 * @brief Initialization, constant-time primitives, CSPRNG, and SHA-256.
 */

#include "shopy_crypto_vault.h"

#include <limits.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sodium.h>

shopy_crypto_status_t shopy_crypto_init(void)
{
    if (sodium_init() < 0) {
        return SHOPY_CRYPTO_ERR_INIT;
    }
    return SHOPY_CRYPTO_OK;
}

void shopy_crypto_memzero(void *ptr, size_t len)
{
    if (ptr == NULL || len == 0u) {
        return;
    }
    sodium_memzero(ptr, len);
    OPENSSL_cleanse(ptr, len);
}

bool shopy_crypto_consttime_eq(const uint8_t *a, const uint8_t *b, size_t len)
{
    if (len == 0u) {
        return true;
    }
    if (a == NULL || b == NULL) {
        return false;
    }
    return sodium_memcmp(a, b, len) == 0;
}

shopy_crypto_status_t shopy_crypto_random_bytes(uint8_t *out, size_t len)
{
    if (len == 0u) {
        return SHOPY_CRYPTO_OK;
    }
    if (out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }
    randombytes_buf(out, len);
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_sha256(
    const uint8_t *data,
    size_t data_len,
    uint8_t digest_out[SHOPY_SHA256_LEN])
{
    static const uint8_t k_empty = 0u;
    const uint8_t *input = NULL;
    EVP_MD_CTX *ctx = NULL;
    unsigned int out_len = 0u;

    if (digest_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (data_len > 0u && data == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    input = (data_len > 0u) ? data : &k_empty;

    ctx = EVP_MD_CTX_new();
    if (ctx == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) != 1 ||
        EVP_DigestUpdate(ctx, input, data_len) != 1 ||
        EVP_DigestFinal_ex(ctx, digest_out, &out_len) != 1 ||
        out_len != SHOPY_SHA256_LEN) {
        EVP_MD_CTX_free(ctx);
        shopy_crypto_memzero(digest_out, SHOPY_SHA256_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    EVP_MD_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}
