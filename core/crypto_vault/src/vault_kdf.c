/**
 * @file vault_kdf.c
 * @brief Argon2id key derivation via libsodium.
 */

#include "shopy_crypto_vault.h"

#include <sodium.h>

shopy_crypto_status_t shopy_argon2id_derive_key(
    const uint8_t *password,
    size_t password_len,
    const uint8_t salt[SHOPY_ARGON2ID_SALT_LEN],
    uint64_t opslimit,
    size_t memlimit_bytes,
    uint8_t *key_out,
    size_t key_len)
{
    static const char k_empty_pw = '\0';
    const char *pw_ptr = NULL;

    if (salt == NULL || key_out == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (password_len > 0u && password == NULL) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (key_len < SHOPY_ARGON2ID_MIN_KEY_LEN || key_len > SHOPY_ARGON2ID_MAX_KEY_LEN) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (opslimit < (uint64_t)crypto_pwhash_argon2id_OPSLIMIT_MIN ||
        opslimit > (uint64_t)crypto_pwhash_argon2id_OPSLIMIT_MAX) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (memlimit_bytes < crypto_pwhash_argon2id_MEMLIMIT_MIN ||
        memlimit_bytes > crypto_pwhash_argon2id_MEMLIMIT_MAX) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (password_len > (size_t)crypto_pwhash_argon2id_PASSWD_MAX) {
        return SHOPY_CRYPTO_ERR_INVALID_ARG;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return SHOPY_CRYPTO_ERR_INIT;
    }

    pw_ptr = (password_len > 0u) ? (const char *)password : &k_empty_pw;

    if (crypto_pwhash_argon2id(
            key_out,
            (unsigned long long)key_len,
            pw_ptr,
            (unsigned long long)password_len,
            salt,
            (unsigned long long)opslimit,
            memlimit_bytes,
            crypto_pwhash_argon2id_ALG_ARGON2ID13) != 0) {
        shopy_crypto_memzero(key_out, key_len);
        return SHOPY_CRYPTO_ERR_OUT_OF_MEMORY;
    }

    return SHOPY_CRYPTO_OK;
}
