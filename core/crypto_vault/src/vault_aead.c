/**
 * @file vault_aead.c
 * @brief AES-256-GCM (OpenSSL EVP) and ChaCha20-Poly1305 (libsodium RFC 8439) AEAD.
 */

#include "shopy_crypto_vault.h"

#include <limits.h>
#include <openssl/evp.h>
#include <sodium.h>

static int feed_gcm_aad(EVP_CIPHER_CTX *ctx, const uint8_t *aad, size_t aad_len)
{
    const size_t chunk_max = (size_t)1u << 30u;
    size_t offset = 0u;

    while (offset < aad_len) {
        size_t rem = aad_len - offset;
        int step = (int)((rem > chunk_max) ? chunk_max : rem);
        int out_len = 0;
        if (EVP_CipherUpdate(ctx, NULL, &out_len, aad + offset, step) != 1) {
            return 0;
        }
        offset += (size_t)step;
    }
    return 1;
}

shopy_crypto_status_t shopy_aes256gcm_encrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *plaintext,
    size_t plaintext_len,
    uint8_t *ciphertext_out,
    uint8_t tag_out[SHOPY_AEAD_TAG_LEN])
{
    static const uint8_t k_empty = 0u;
    const size_t chunk_max = (size_t)1u << 30u;
    EVP_CIPHER_CTX *ctx = NULL;
    size_t offset = 0u;
    int final_len = 0;
    uint8_t final_buf[16];

    if (key == NULL || nonce == NULL || tag_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (aad_len > 0u && aad == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (plaintext_len > 0u && (plaintext == NULL || ciphertext_out == NULL)) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    ctx = EVP_CIPHER_CTX_new();
    if (ctx == NULL) {
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, SHOPY_AEAD_NONCE_LEN, NULL) != 1 ||
        EVP_EncryptInit_ex(ctx, NULL, NULL, key, nonce) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    if (aad_len > 0u && feed_gcm_aad(ctx, aad, aad_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    if (plaintext_len == 0u) {
        int out_len = 0;
        if (EVP_EncryptUpdate(ctx, final_buf, &out_len, &k_empty, 0) != 1) {
            EVP_CIPHER_CTX_free(ctx);
            return SHOPY_CRYPTO_ERR_INTERNAL;
        }
    } else {
        while (offset < plaintext_len) {
            size_t rem = plaintext_len - offset;
            int step = (int)((rem > chunk_max) ? chunk_max : rem);
            int out_len = 0;
            if (EVP_EncryptUpdate(
                    ctx, ciphertext_out + offset, &out_len, plaintext + offset, step) != 1 ||
                out_len != step) {
                EVP_CIPHER_CTX_free(ctx);
                shopy_crypto_memzero(ciphertext_out, plaintext_len);
                return SHOPY_CRYPTO_ERR_INTERNAL;
            }
            offset += (size_t)step;
        }
    }

    if (EVP_EncryptFinal_ex(ctx, final_buf, &final_len) != 1 || final_len != 0 ||
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, SHOPY_AEAD_TAG_LEN, tag_out) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        if (plaintext_len > 0u) {
            shopy_crypto_memzero(ciphertext_out, plaintext_len);
        }
        shopy_crypto_memzero(tag_out, SHOPY_AEAD_TAG_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    shopy_crypto_memzero(final_buf, sizeof(final_buf));
    EVP_CIPHER_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_aes256gcm_decrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *ciphertext,
    size_t ciphertext_len,
    const uint8_t tag[SHOPY_AEAD_TAG_LEN],
    uint8_t *plaintext_out)
{
    static const uint8_t k_empty = 0u;
    const size_t chunk_max = (size_t)1u << 30u;
    EVP_CIPHER_CTX *ctx = NULL;
    uint8_t tag_copy[SHOPY_AEAD_TAG_LEN];
    uint8_t final_buf[16];
    size_t offset = 0u;
    int final_len = 0;

    if (key == NULL || nonce == NULL || tag == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (aad_len > 0u && aad == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (ciphertext_len > 0u && (ciphertext == NULL || plaintext_out == NULL)) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }

    for (size_t i = 0u; i < SHOPY_AEAD_TAG_LEN; ++i) {
        tag_copy[i] = tag[i];
    }

    ctx = EVP_CIPHER_CTX_new();
    if (ctx == NULL) {
        shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, SHOPY_AEAD_NONCE_LEN, NULL) != 1 ||
        EVP_DecryptInit_ex(ctx, NULL, NULL, key, nonce) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    if (aad_len > 0u && feed_gcm_aad(ctx, aad, aad_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    if (ciphertext_len == 0u) {
        int out_len = 0;
        if (EVP_DecryptUpdate(ctx, final_buf, &out_len, &k_empty, 0) != 1) {
            EVP_CIPHER_CTX_free(ctx);
            shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
            return SHOPY_CRYPTO_ERR_INTERNAL;
        }
    } else {
        while (offset < ciphertext_len) {
            size_t rem = ciphertext_len - offset;
            int step = (int)((rem > chunk_max) ? chunk_max : rem);
            int out_len = 0;
            if (EVP_DecryptUpdate(
                    ctx, plaintext_out + offset, &out_len, ciphertext + offset, step) != 1 ||
                out_len != step) {
                EVP_CIPHER_CTX_free(ctx);
                shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
                shopy_crypto_memzero(plaintext_out, ciphertext_len);
                return SHOPY_CRYPTO_ERR_INTERNAL;
            }
            offset += (size_t)step;
        }
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, SHOPY_AEAD_TAG_LEN, tag_copy) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
        if (ciphertext_len > 0u) {
            shopy_crypto_memzero(plaintext_out, ciphertext_len);
        }
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }

    if (EVP_DecryptFinal_ex(ctx, final_buf, &final_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
        shopy_crypto_memzero(final_buf, sizeof(final_buf));
        if (ciphertext_len > 0u) {
            shopy_crypto_memzero(plaintext_out, ciphertext_len);
        }
        return SHOPY_CRYPTO_ERR_AUTH_FAILED;
    }

    shopy_crypto_memzero(tag_copy, sizeof(tag_copy));
    shopy_crypto_memzero(final_buf, sizeof(final_buf));
    EVP_CIPHER_CTX_free(ctx);
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_chacha20poly1305_encrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *plaintext,
    size_t plaintext_len,
    uint8_t *ciphertext_out,
    uint8_t tag_out[SHOPY_AEAD_TAG_LEN])
{
    static const uint8_t k_empty = 0u;
    uint8_t dummy_out = 0u;
    unsigned long long mac_len = 0ULL;

    if (key == NULL || nonce == NULL || tag_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (aad_len > 0u && aad == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (plaintext_len > 0u && (plaintext == NULL || ciphertext_out == NULL)) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    if (crypto_aead_chacha20poly1305_ietf_encrypt_detached(
            (plaintext_len > 0u) ? ciphertext_out : &dummy_out,
            tag_out,
            &mac_len,
            (plaintext_len > 0u) ? plaintext : &k_empty,
            (unsigned long long)plaintext_len,
            (aad_len > 0u) ? aad : &k_empty,
            (unsigned long long)aad_len,
            NULL,
            nonce,
            key) != 0 ||
        mac_len != SHOPY_AEAD_TAG_LEN) {
        if (plaintext_len > 0u) {
            shopy_crypto_memzero(ciphertext_out, plaintext_len);
        }
        shopy_crypto_memzero(tag_out, SHOPY_AEAD_TAG_LEN);
        return SHOPY_CRYPTO_ERR_INTERNAL;
    }
    return SHOPY_CRYPTO_OK;
}

shopy_crypto_status_t shopy_chacha20poly1305_decrypt(
    const uint8_t key[SHOPY_AEAD_KEY_LEN],
    const uint8_t nonce[SHOPY_AEAD_NONCE_LEN],
    const uint8_t *aad,
    size_t aad_len,
    const uint8_t *ciphertext,
    size_t ciphertext_len,
    const uint8_t tag[SHOPY_AEAD_TAG_LEN],
    uint8_t *plaintext_out)
{
    static const uint8_t k_empty = 0u;
    uint8_t dummy_out = 0u;

    if (key == NULL || nonce == NULL || tag == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (aad_len > 0u && aad == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (ciphertext_len > 0u && (ciphertext == NULL || plaintext_out == NULL)) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    if (crypto_aead_chacha20poly1305_ietf_decrypt_detached(
            (ciphertext_len > 0u) ? plaintext_out : &dummy_out,
            NULL,
            (ciphertext_len > 0u) ? ciphertext : &k_empty,
            (unsigned long long)ciphertext_len,
            tag,
            (aad_len > 0u) ? aad : &k_empty,
            (unsigned long long)aad_len,
            nonce,
            key) != 0) {
        if (ciphertext_len > 0u) {
            shopy_crypto_memzero(plaintext_out, ciphertext_len);
        }
        return SHOPY_CRYPTO_ERR_AUTH_FAILED;
    }
    return SHOPY_CRYPTO_OK;
}
