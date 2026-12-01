/**
 * @file test_crypto_vault.c
 * @brief Comprehensive C17 unit tests for /core/crypto_vault/ (Phase 2A).
 */

#include "shopy_crypto_vault.h"

#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_tests_run = 0;
static int g_tests_failed = 0;

#define ASSERT_TRUE(cond)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define ASSERT_EQ_INT(expected, actual)                                         \
    do {                                                                        \
        long long _e = (long long)(expected);                                   \
        long long _a = (long long)(actual);                                     \
        if (_e != _a) {                                                         \
            fprintf(stderr, "FAIL %s:%d: expected %lld, got %lld (%s)\n",       \
                    __FILE__, __LINE__, _e, _a, #actual);                       \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define ASSERT_MEM_EQ(expected, actual, len)                                    \
    do {                                                                        \
        if (memcmp((expected), (actual), (len)) != 0) {                         \
            fprintf(stderr, "FAIL %s:%d: memory mismatch (%s vs %s)\n",         \
                    __FILE__, __LINE__, #expected, #actual);                    \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define RUN_TEST(fn)                                                            \
    do {                                                                        \
        g_tests_run += 1;                                                       \
        if ((fn)() != 0) {                                                      \
            fprintf(stderr, "[FAIL] %s\n", #fn);                                \
            g_tests_failed += 1;                                                \
        } else {                                                                \
            printf("[PASS] %s\n", #fn);                                         \
        }                                                                       \
    } while (0)

static int test_init_and_primitives(void)
{
    static const uint8_t k_sha_empty[32] = {
        0xe3, 0xb0, 0xc4, 0x42, 0x98, 0xfc, 0x1c, 0x14,
        0x9a, 0xfb, 0xf4, 0xc8, 0x99, 0x6f, 0xb9, 0x24,
        0x27, 0xae, 0x41, 0xe4, 0x64, 0x9b, 0x93, 0x4c,
        0xa4, 0x95, 0x99, 0x1b, 0x78, 0x52, 0xb8, 0x55
    };
    static const uint8_t k_sha_abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
    };
    uint8_t digest[32];
    uint8_t buf_a[32];
    uint8_t buf_b[32];
    uint8_t rand_a[32];
    uint8_t rand_b[32];

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_init());
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_init());

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(NULL, 0u, digest));
    ASSERT_MEM_EQ(k_sha_empty, digest, 32u);

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256((const uint8_t *)"abc", 3u, digest));
    ASSERT_MEM_EQ(k_sha_abc, digest, 32u);

    ASSERT_EQ_INT(SHOPY_CRYPTO_ERR_INVALID_ARG, shopy_sha256(NULL, 1u, digest));
    ASSERT_EQ_INT(SHOPY_CRYPTO_ERR_INVALID_ARG, shopy_sha256((const uint8_t *)"a", 1u, NULL));

    memset(buf_a, 0x5a, sizeof(buf_a));
    memset(buf_b, 0x5a, sizeof(buf_b));
    ASSERT_TRUE(shopy_crypto_consttime_eq(buf_a, buf_b, sizeof(buf_a)));
    ASSERT_TRUE(shopy_crypto_consttime_eq(NULL, NULL, 0u));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(NULL, buf_b, 1u));

    buf_b[31] ^= 0x01u;
    ASSERT_TRUE(!shopy_crypto_consttime_eq(buf_a, buf_b, sizeof(buf_a)));

    shopy_crypto_memzero(buf_a, sizeof(buf_a));
    for (size_t i = 0u; i < sizeof(buf_a); ++i) {
        ASSERT_EQ_INT(0, buf_a[i]);
    }
    shopy_crypto_memzero(NULL, 16u);

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(rand_a, sizeof(rand_a)));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(rand_b, sizeof(rand_b)));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(rand_a, rand_b, sizeof(rand_a)));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(NULL, 0u));
    ASSERT_EQ_INT(SHOPY_CRYPTO_ERR_INVALID_ARG, shopy_crypto_random_bytes(NULL, 8u));

    return 0;
}

static int test_ed25519_rfc8032_and_manifests(void)
{
    /* RFC 8032 Section 7.1 Test Vector 1 (empty message) */
    static const uint8_t k_seed1[32] = {
        0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60,
        0xba, 0x84, 0x4a, 0xf4, 0x92, 0xec, 0x2c, 0xc4,
        0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32, 0x69, 0x19,
        0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60
    };
    static const uint8_t k_pub1[32] = {
        0xd7, 0x5a, 0x98, 0x01, 0x82, 0xb1, 0x0a, 0xb7,
        0xd5, 0x4b, 0xfe, 0xd3, 0xc9, 0x64, 0x07, 0x3a,
        0x0e, 0xe1, 0x72, 0xf3, 0xda, 0xa6, 0x23, 0x25,
        0xaf, 0x02, 0x1a, 0x68, 0xf7, 0x07, 0x51, 0x1a
    };
    static const uint8_t k_sig1[64] = {
        0xe5, 0x56, 0x43, 0x00, 0xc3, 0x60, 0xac, 0x72,
        0x90, 0x86, 0xe2, 0xcc, 0x80, 0x6e, 0x82, 0x8a,
        0x84, 0x87, 0x7f, 0x1e, 0xb8, 0xe5, 0xd9, 0x74,
        0xd8, 0x73, 0xe0, 0x65, 0x22, 0x49, 0x01, 0x55,
        0x5f, 0xb8, 0x82, 0x15, 0x90, 0xa3, 0x3b, 0xac,
        0xc6, 0x1e, 0x39, 0x70, 0x1c, 0xf9, 0xb4, 0x6b,
        0xd2, 0x5b, 0xf5, 0xf0, 0x59, 0x5b, 0xbe, 0x24,
        0x65, 0x51, 0x41, 0x43, 0x8e, 0x7a, 0x10, 0x0b
    };

    /* RFC 8032 Section 7.1 Test Vector 2 (1-byte message 0x72) */
    static const uint8_t k_seed2[32] = {
        0x4c, 0xcd, 0x08, 0x9b, 0x28, 0xff, 0x96, 0xda,
        0x9d, 0xb6, 0xc3, 0x46, 0xec, 0x11, 0x4e, 0x0f,
        0x5b, 0x8a, 0x31, 0x9f, 0x35, 0xab, 0xa6, 0x24,
        0xda, 0x8c, 0xf6, 0xed, 0x4f, 0xb8, 0xa6, 0xfb
    };
    static const uint8_t k_pub2[32] = {
        0x3d, 0x40, 0x17, 0xc3, 0xe8, 0x43, 0x89, 0x5a,
        0x92, 0xb7, 0x0a, 0xa7, 0x4d, 0x1b, 0x7e, 0xbc,
        0x9c, 0x98, 0x2c, 0xcf, 0x2e, 0xc4, 0x96, 0x8c,
        0xc0, 0xcd, 0x55, 0xf1, 0x2a, 0xf4, 0x66, 0x0c
    };
    static const uint8_t k_msg2[1] = { 0x72u };
    static const uint8_t k_sig2[64] = {
        0x92, 0xa0, 0x09, 0xa9, 0xf0, 0xd4, 0xca, 0xb8,
        0x72, 0x0e, 0x82, 0x0b, 0x5f, 0x64, 0x25, 0x40,
        0xa2, 0xb2, 0x7b, 0x54, 0x16, 0x50, 0x3f, 0x8f,
        0xb3, 0x76, 0x22, 0x23, 0xeb, 0xdb, 0x69, 0xda,
        0x08, 0x5a, 0xc1, 0xe4, 0x3e, 0x15, 0x99, 0x6e,
        0x45, 0x8f, 0x36, 0x13, 0xd0, 0xf1, 0x1d, 0x8c,
        0x38, 0x7b, 0x2e, 0xae, 0xb4, 0x30, 0x2a, 0xee,
        0xb0, 0x0d, 0x29, 0x16, 0x12, 0xbb, 0x0c, 0x00
    };

    uint8_t pub[32];
    uint8_t sec[64];
    uint8_t sig[64];
    uint8_t sig_repeat[64];

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_from_seed(k_seed1, pub, sec));
    ASSERT_MEM_EQ(k_pub1, pub, 32u);
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_sign_detached(NULL, 0u, sec, sig));
    ASSERT_MEM_EQ(k_sig1, sig, 64u);
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_verify_detached(NULL, 0u, pub, sig));

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_from_seed(k_seed2, pub, sec));
    ASSERT_MEM_EQ(k_pub2, pub, 32u);
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_sign_detached(k_msg2, 1u, sec, sig));
    ASSERT_MEM_EQ(k_sig2, sig, 64u);
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_verify_detached(k_msg2, 1u, pub, sig));

    /* Domain-separated manifest signing + determinism + tamper checks */
    const uint8_t manifest[] = "{\"duka\":\"zim-042\",\"amount_cents\":25000}";
    uint8_t tampered_manifest[sizeof(manifest)];
    memcpy(tampered_manifest, manifest, sizeof(manifest));

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_generate(pub, sec));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_sign_manifest(
            SHOPY_DOMAIN_POS_OFFLINE_TX, manifest, sizeof(manifest) - 1u, sec, sig));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_sign_manifest(
            SHOPY_DOMAIN_POS_OFFLINE_TX, manifest, sizeof(manifest) - 1u, sec, sig_repeat));
    ASSERT_MEM_EQ(sig, sig_repeat, 64u);

    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_verify_manifest(
            SHOPY_DOMAIN_POS_OFFLINE_TX, manifest, sizeof(manifest) - 1u, pub, sig));

    /* Cross-domain verification must fail */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_ed25519_verify_manifest(
            SHOPY_DOMAIN_B2B_QR_CHALLENGE, manifest, sizeof(manifest) - 1u, pub, sig));

    /* Raw detached verification must fail for domain-separated manifest signature */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_ed25519_verify_detached(manifest, sizeof(manifest) - 1u, pub, sig));

    /* Empty manifest is valid if consistently verified */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_sign_manifest(SHOPY_DOMAIN_MERKLE_BATCH, NULL, 0u, sec, sig_repeat));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_verify_manifest(SHOPY_DOMAIN_MERKLE_BATCH, NULL, 0u, pub, sig_repeat));

    /* 1-bit manifest tamper */
    tampered_manifest[10] ^= 0x01u;
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_ed25519_verify_manifest(
            SHOPY_DOMAIN_POS_OFFLINE_TX, tampered_manifest, sizeof(manifest) - 1u, pub, sig));

    /* 1-bit signature tamper */
    sig[63] ^= 0x80u;
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_ed25519_verify_manifest(
            SHOPY_DOMAIN_POS_OFFLINE_TX, manifest, sizeof(manifest) - 1u, pub, sig));

    /* Invalid domain and NULL arg checks */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_ed25519_sign_manifest((shopy_manifest_domain_t)99u, manifest, 4u, sec, sig));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_ed25519_verify_manifest(SHOPY_DOMAIN_DENI_LEDGER, NULL, 4u, pub, sig));

    shopy_crypto_memzero(sec, sizeof(sec));
    return 0;
}

static int test_aes256gcm_and_chacha20poly1305(void)
{
    /* NIST SP 800-38D AES-256-GCM Test Case 14 (zero key, zero IV, no AAD, 16 zero bytes) */
    static const uint8_t k_gcm_zero_key[32] = { 0 };
    static const uint8_t k_gcm_zero_iv[12] = { 0 };
    static const uint8_t k_gcm_zero_pt[16] = { 0 };
    static const uint8_t k_gcm_exp_ct[16] = {
        0xce, 0xa7, 0x40, 0x3d, 0x4d, 0x60, 0x6b, 0x6e,
        0x07, 0x4e, 0xc5, 0xd3, 0xba, 0xf3, 0x9d, 0x18
    };
    static const uint8_t k_gcm_exp_tag[16] = {
        0xd0, 0xd1, 0xc8, 0xa7, 0x99, 0x99, 0x6b, 0xf0,
        0x26, 0x5b, 0x98, 0xb5, 0xd4, 0x8a, 0xb9, 0x19
    };

    /* RFC 8439 Section 2.8.2 ChaCha20-Poly1305 Test Vector */
    static const uint8_t k_cc_key[32] = {
        0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
        0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
        0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
        0x98, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f
    };
    static const uint8_t k_cc_nonce[12] = {
        0x07, 0x00, 0x00, 0x00, 0x40, 0x41, 0x42, 0x43,
        0x44, 0x45, 0x46, 0x47
    };
    static const uint8_t k_cc_aad[12] = {
        0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3,
        0xc4, 0xc5, 0xc6, 0xc7
    };
    static const char k_cc_pt[] =
        "Ladies and Gentlemen of the class of '99: "
        "If I could offer you only one tip for the future, sunscreen would be it.";
    static const uint8_t k_cc_exp_ct[114] = {
        0xd3, 0x1a, 0x8d, 0x34, 0x64, 0x8e, 0x60, 0xdb,
        0x7b, 0x86, 0xaf, 0xbc, 0x53, 0xef, 0x7e, 0xc2,
        0xa4, 0xad, 0xed, 0x51, 0x29, 0x6e, 0x08, 0xfe,
        0xa9, 0xe2, 0xb5, 0xa7, 0x36, 0xee, 0x62, 0xd6,
        0x3d, 0xbe, 0xa4, 0x5e, 0x8c, 0xa9, 0x67, 0x12,
        0x82, 0xfa, 0xfb, 0x69, 0xda, 0x92, 0x72, 0x8b,
        0x1a, 0x71, 0xde, 0x0a, 0x9e, 0x06, 0x0b, 0x29,
        0x05, 0xd6, 0xa5, 0xb6, 0x7e, 0xcd, 0x3b, 0x36,
        0x92, 0xdd, 0xbd, 0x7f, 0x2d, 0x77, 0x8b, 0x8c,
        0x98, 0x03, 0xae, 0xe3, 0x28, 0x09, 0x1b, 0x58,
        0xfa, 0xb3, 0x24, 0xe4, 0xfa, 0xd6, 0x75, 0x94,
        0x55, 0x85, 0x80, 0x8b, 0x48, 0x31, 0xd7, 0xbc,
        0x3f, 0xf4, 0xde, 0xf0, 0x8e, 0x4b, 0x7a, 0x9d,
        0xe5, 0x76, 0xd2, 0x65, 0x86, 0xce, 0xc6, 0x4b,
        0x61, 0x16
    };
    static const uint8_t k_cc_exp_tag[16] = {
        0x1a, 0xe1, 0x0b, 0x59, 0x4f, 0x09, 0xe2, 0x6a,
        0x7e, 0x90, 0x2e, 0xcb, 0xd0, 0x60, 0x06, 0x91
    };

    uint8_t ct[128];
    uint8_t pt_out[128];
    uint8_t tag[16];

    /* AES-256-GCM KAT */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_aes256gcm_encrypt(
            k_gcm_zero_key, k_gcm_zero_iv, NULL, 0u, k_gcm_zero_pt, 16u, ct, tag));
    ASSERT_MEM_EQ(k_gcm_exp_ct, ct, 16u);
    ASSERT_MEM_EQ(k_gcm_exp_tag, tag, 16u);
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_aes256gcm_decrypt(
            k_gcm_zero_key, k_gcm_zero_iv, NULL, 0u, ct, 16u, tag, pt_out));
    ASSERT_MEM_EQ(k_gcm_zero_pt, pt_out, 16u);

    /* ChaCha20-Poly1305 RFC 8439 KAT */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_chacha20poly1305_encrypt(
            k_cc_key, k_cc_nonce, k_cc_aad, sizeof(k_cc_aad),
            (const uint8_t *)k_cc_pt, 114u, ct, tag));
    ASSERT_MEM_EQ(k_cc_exp_ct, ct, 114u);
    ASSERT_MEM_EQ(k_cc_exp_tag, tag, 16u);
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_chacha20poly1305_decrypt(
            k_cc_key, k_cc_nonce, k_cc_aad, sizeof(k_cc_aad),
            ct, 114u, tag, pt_out));
    ASSERT_MEM_EQ(k_cc_pt, pt_out, 114u);

    /* Tamper tests & zeroization-on-failure for both ciphers */
    static const size_t k_sizes[] = { 0u, 1u, 15u, 16u, 17u, 64u, 4096u };
    for (size_t s_idx = 0u; s_idx < sizeof(k_sizes) / sizeof(k_sizes[0]); ++s_idx) {
        size_t len = k_sizes[s_idx];
        uint8_t *src = (len > 0u) ? (uint8_t *)malloc(len) : NULL;
        uint8_t *enc = (len > 0u) ? (uint8_t *)malloc(len) : NULL;
        uint8_t *dec = (len > 0u) ? (uint8_t *)malloc(len) : NULL;
        uint8_t aad_buf[19];
        uint8_t key[32];
        uint8_t nonce[12];
        uint8_t bad_tag[16];

        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(key, sizeof(key)));
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(nonce, sizeof(nonce)));
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(aad_buf, sizeof(aad_buf)));
        if (len > 0u) {
            ASSERT_TRUE(src != NULL && enc != NULL && dec != NULL);
            ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(src, len));
        }

        /* AES-256-GCM round-trip */
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_aes256gcm_encrypt(key, nonce, aad_buf, sizeof(aad_buf), src, len, enc, tag));
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_aes256gcm_decrypt(key, nonce, aad_buf, sizeof(aad_buf), enc, len, tag, dec));
        if (len > 0u) {
            ASSERT_MEM_EQ(src, dec, len);
        }

        /* AAD tamper */
        aad_buf[0] ^= 0x01u;
        if (len > 0u) {
            memset(dec, 0xAA, len);
        }
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_ERR_AUTH_FAILED,
            shopy_aes256gcm_decrypt(key, nonce, aad_buf, sizeof(aad_buf), enc, len, tag, dec));
        for (size_t i = 0u; i < len; ++i) {
            ASSERT_EQ_INT(0, dec[i]);
        }
        aad_buf[0] ^= 0x01u;

        /* Tag tamper */
        memcpy(bad_tag, tag, 16u);
        bad_tag[15] ^= 0x04u;
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_ERR_AUTH_FAILED,
            shopy_aes256gcm_decrypt(key, nonce, aad_buf, sizeof(aad_buf), enc, len, bad_tag, dec));

        /* Ciphertext tamper */
        if (len > 0u) {
            enc[len - 1u] ^= 0x01u;
            memset(dec, 0xBB, len);
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_ERR_AUTH_FAILED,
                shopy_aes256gcm_decrypt(key, nonce, aad_buf, sizeof(aad_buf), enc, len, tag, dec));
            for (size_t i = 0u; i < len; ++i) {
                ASSERT_EQ_INT(0, dec[i]);
            }
        }

        /* ChaCha20-Poly1305 round-trip */
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_chacha20poly1305_encrypt(
                key, nonce, aad_buf, sizeof(aad_buf), src, len, enc, tag));
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_chacha20poly1305_decrypt(
                key, nonce, aad_buf, sizeof(aad_buf), enc, len, tag, dec));
        if (len > 0u) {
            ASSERT_MEM_EQ(src, dec, len);
        }

        /* ChaCha20 tag tamper & zeroization */
        memcpy(bad_tag, tag, 16u);
        bad_tag[0] ^= 0x80u;
        if (len > 0u) {
            memset(dec, 0xCC, len);
        }
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_ERR_AUTH_FAILED,
            shopy_chacha20poly1305_decrypt(
                key, nonce, aad_buf, sizeof(aad_buf), enc, len, bad_tag, dec));
        for (size_t i = 0u; i < len; ++i) {
            ASSERT_EQ_INT(0, dec[i]);
        }

        free(src);
        free(enc);
        free(dec);
    }

    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_aes256gcm_encrypt(NULL, k_gcm_zero_iv, NULL, 0u, NULL, 0u, NULL, tag));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_chacha20poly1305_decrypt(k_cc_key, k_cc_nonce, NULL, 1u, NULL, 0u, tag, NULL));

    return 0;
}

static int test_argon2id_kdf(void)
{
    static const uint8_t k_salt1[16] = {
        0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
        0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0, 0x01
    };
    static const uint8_t k_salt2[16] = {
        0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
        0x90, 0xa0, 0xb0, 0xc0, 0xd0, 0xe0, 0xf0, 0x02
    };
    const uint8_t pin[] = "duka-pin-4821";
    uint8_t key1[32];
    uint8_t key2[32];
    uint8_t key_diff_salt[32];
    uint8_t key_diff_pw[32];
    uint8_t key_64[64];

    const uint64_t ops_fast = (uint64_t)crypto_pwhash_argon2id_OPSLIMIT_MIN;
    const size_t mem_fast = (size_t)crypto_pwhash_argon2id_MEMLIMIT_MIN;

    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(pin, sizeof(pin) - 1u, k_salt1, ops_fast, mem_fast, key1, 32u));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(pin, sizeof(pin) - 1u, k_salt1, ops_fast, mem_fast, key2, 32u));
    ASSERT_MEM_EQ(key1, key2, 32u);

    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(
            pin, sizeof(pin) - 1u, k_salt2, ops_fast, mem_fast, key_diff_salt, 32u));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(key1, key_diff_salt, 32u));

    const uint8_t pin2[] = "duka-pin-4822";
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(
            pin2, sizeof(pin2) - 1u, k_salt1, ops_fast, mem_fast, key_diff_pw, 32u));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(key1, key_diff_pw, 32u));

    /* Empty password and 64-byte output supported */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(NULL, 0u, k_salt1, ops_fast, mem_fast, key_64, 64u));

    /* Production profile sanity check (64 MiB, ops=3) */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_argon2id_derive_key(
            pin, sizeof(pin) - 1u, k_salt1,
            SHOPY_ARGON2ID_OPSLIMIT_PROD, SHOPY_ARGON2ID_MEMLIMIT_PROD, key2, 32u));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(key1, key2, 32u));

    /* Bounds rejections */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_argon2id_derive_key(pin, 4u, k_salt1, ops_fast, mem_fast, key1, 15u));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_argon2id_derive_key(pin, 4u, k_salt1, ops_fast, mem_fast, key_64, 65u));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_argon2id_derive_key(pin, 4u, k_salt1, 0u, mem_fast, key1, 32u));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_INVALID_ARG,
        shopy_argon2id_derive_key(pin, 4u, k_salt1, ops_fast, 1024u, key1, 32u));

    shopy_crypto_memzero(key1, sizeof(key1));
    shopy_crypto_memzero(key2, sizeof(key2));
    shopy_crypto_memzero(key_64, sizeof(key_64));
    return 0;
}

static int test_merkle_domain_separation_and_exhaustive_proofs(void)
{
    static const size_t k_max_n = 33u;
    uint8_t leaves[33][32];
    uint8_t roots[34][32];
    uint8_t empty_sha[32];
    shopy_merkle_tree_t *tree = shopy_merkle_tree_create(4u);

    ASSERT_TRUE(tree != NULL);
    ASSERT_EQ_INT(0, (long long)shopy_merkle_tree_size(tree));

    /* Empty tree root matches SHA256("") */
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(NULL, 0u, empty_sha));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_tree_root(tree, roots[0]));
    ASSERT_MEM_EQ(empty_sha, roots[0], 32u);

    /* Domain separation: 0x00 leaf prefix != 0x01 node prefix for identical 64-byte payload */
    uint8_t combined[64];
    uint8_t leaf_h[32];
    uint8_t node_h[32];
    memset(combined, 0x42, sizeof(combined));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_hash_leaf(combined, 64u, leaf_h));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_hash_node(combined, combined + 32u, node_h));
    ASSERT_TRUE(!shopy_crypto_consttime_eq(leaf_h, node_h, 32u));

    /* Build tree of 33 leaves, snapshotting every prefix root */
    for (size_t i = 0u; i < k_max_n; ++i) {
        uint8_t payload[64];
        size_t idx = 9999u;
        snprintf((char *)payload, sizeof(payload), "tx-zimmerman-%04zu", i);
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_hash_leaf(payload, strlen((const char *)payload), leaves[i]));
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_tree_append_payload(
                tree, payload, strlen((const char *)payload), &idx));
        ASSERT_EQ_INT((long long)i, (long long)idx);
        ASSERT_EQ_INT((long long)(i + 1u), (long long)shopy_merkle_tree_size(tree));
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_tree_root(tree, roots[i + 1u]));
    }

    /* Verify historical roots match root_at_size */
    for (size_t n = 0u; n <= k_max_n; ++n) {
        uint8_t hist[32];
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_tree_root_at_size(tree, n, hist));
        ASSERT_MEM_EQ(roots[n], hist, 32u);
    }

    /* Exhaustive inclusion proofs for ALL n in [1..33] and ALL m in [0..n-1] */
    for (size_t n = 1u; n <= k_max_n; ++n) {
        for (size_t m = 0u; m < n; ++m) {
            shopy_merkle_proof_t proof;
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_OK,
                shopy_merkle_tree_inclusion_proof(tree, m, n, &proof));
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_OK,
                shopy_merkle_verify_inclusion(leaves[m], m, n, roots[n], &proof));

            /* Tamper leaf hash */
            uint8_t bad_leaf[32];
            memcpy(bad_leaf, leaves[m], 32u);
            bad_leaf[0] ^= 0x01u;
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_ERR_VERIFY_FAILED,
                shopy_merkle_verify_inclusion(bad_leaf, m, n, roots[n], &proof));

            /* Wrong index (may fail either root check or proof-shape check in unbalanced trees) */
            if (n > 1u) {
                size_t wrong_m = (m + 1u < n) ? (m + 1u) : (m - 1u);
                shopy_crypto_status_t wrong_rc =
                    shopy_merkle_verify_inclusion(leaves[m], wrong_m, n, roots[n], &proof);
                ASSERT_TRUE(
                    wrong_rc == SHOPY_CRYPTO_ERR_VERIFY_FAILED ||
                    wrong_rc == SHOPY_CRYPTO_ERR_INVALID_PROOF);
            }

            /* Tamper proof node or length */
            if (proof.node_count > 0u) {
                shopy_merkle_proof_t bad_proof = proof;
                bad_proof.hashes[0][7] ^= 0x20u;
                ASSERT_EQ_INT(
                    SHOPY_CRYPTO_ERR_VERIFY_FAILED,
                    shopy_merkle_verify_inclusion(leaves[m], m, n, roots[n], &bad_proof));

                bad_proof = proof;
                bad_proof.node_count -= 1u;
                ASSERT_TRUE(
                    shopy_merkle_verify_inclusion(leaves[m], m, n, roots[n], &bad_proof) !=
                    SHOPY_CRYPTO_OK);
            }
        }
    }

    /* Exhaustive consistency proofs for ALL 1 <= old_size <= new_size <= 33 */
    for (size_t old_n = 1u; old_n <= k_max_n; ++old_n) {
        for (size_t new_n = old_n; new_n <= k_max_n; ++new_n) {
            shopy_merkle_proof_t cproof;
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_OK,
                shopy_merkle_tree_consistency_proof(tree, old_n, new_n, &cproof));
            ASSERT_EQ_INT(
                SHOPY_CRYPTO_OK,
                shopy_merkle_verify_consistency(
                    old_n, new_n, roots[old_n], roots[new_n], &cproof));

            if (old_n < new_n) {
                /* Tamper old_root */
                uint8_t bad_old[32];
                memcpy(bad_old, roots[old_n], 32u);
                bad_old[31] ^= 0x01u;
                ASSERT_EQ_INT(
                    SHOPY_CRYPTO_ERR_VERIFY_FAILED,
                    shopy_merkle_verify_consistency(
                        old_n, new_n, bad_old, roots[new_n], &cproof));

                /* Tamper proof hash */
                shopy_merkle_proof_t bad_cproof = cproof;
                bad_cproof.hashes[bad_cproof.node_count - 1u][0] ^= 0x01u;
                ASSERT_EQ_INT(
                    SHOPY_CRYPTO_ERR_VERIFY_FAILED,
                    shopy_merkle_verify_consistency(
                        old_n, new_n, roots[old_n], roots[new_n], &bad_cproof));
            }
        }
    }

    shopy_merkle_tree_destroy(tree);
    shopy_merkle_tree_destroy(NULL);
    return 0;
}

static int test_audit_chain_fork_tamper_detection(void)
{
    shopy_merkle_tree_t *honest = shopy_merkle_tree_create(0u);
    shopy_merkle_tree_t *forked = shopy_merkle_tree_create(0u);
    uint8_t prev_h[32];
    uint8_t prev_f[32];
    uint8_t leaf_h[32];
    uint8_t leaf_f[32];
    uint8_t honest_root_5[32];
    uint8_t forked_root_8[32];
    uint8_t pub[32];
    uint8_t sec[64];
    uint8_t root_sig[64];
    shopy_merkle_proof_t cproof;

    ASSERT_TRUE(honest != NULL && forked != NULL);
    memset(prev_h, 0, sizeof(prev_h));
    memset(prev_f, 0, sizeof(prev_f));

    for (uint64_t seq = 1u; seq <= 8u; ++seq) {
        char entry_h[96];
        char entry_f[96];
        snprintf(entry_h, sizeof(entry_h), "{\"seq\":%llu,\"cents\":1500}", (unsigned long long)seq);
        if (seq == 3u) {
            /* Attacker alters historical transaction #3 on forked device */
            snprintf(entry_f, sizeof(entry_f), "{\"seq\":%llu,\"cents\":0}", (unsigned long long)seq);
        } else {
            snprintf(entry_f, sizeof(entry_f), "%s", entry_h);
        }

        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_hash_audit_entry(
                seq, prev_h, (const uint8_t *)entry_h, strlen(entry_h), leaf_h));
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_tree_append_leaf_hash(honest, leaf_h, NULL));
        memcpy(prev_h, leaf_h, 32u);

        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_hash_audit_entry(
                seq, prev_f, (const uint8_t *)entry_f, strlen(entry_f), leaf_f));
        ASSERT_EQ_INT(
            SHOPY_CRYPTO_OK,
            shopy_merkle_tree_append_leaf_hash(forked, leaf_f, NULL));
        memcpy(prev_f, leaf_f, 32u);

        if (seq == 5u) {
            ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_tree_root(honest, honest_root_5));
        }
    }

    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_merkle_tree_root(forked, forked_root_8));

    /* Consistency proof generated from forked tree MUST NOT reconcile with honest root at size 5 */
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_merkle_tree_consistency_proof(forked, 5u, 8u, &cproof));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_merkle_verify_consistency(5u, 8u, honest_root_5, forked_root_8, &cproof));

    /* Sign honest Merkle root checkpoint and verify */
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_generate(pub, sec));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_sign_manifest(SHOPY_DOMAIN_MERKLE_BATCH, honest_root_5, 32u, sec, root_sig));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_OK,
        shopy_ed25519_verify_manifest(SHOPY_DOMAIN_MERKLE_BATCH, honest_root_5, 32u, pub, root_sig));
    ASSERT_EQ_INT(
        SHOPY_CRYPTO_ERR_VERIFY_FAILED,
        shopy_ed25519_verify_manifest(SHOPY_DOMAIN_MERKLE_BATCH, forked_root_8, 32u, pub, root_sig));

    shopy_crypto_memzero(sec, sizeof(sec));
    shopy_merkle_tree_destroy(honest);
    shopy_merkle_tree_destroy(forked);
    return 0;
}

int main(void)
{
    RUN_TEST(test_init_and_primitives);
    RUN_TEST(test_ed25519_rfc8032_and_manifests);
    RUN_TEST(test_aes256gcm_and_chacha20poly1305);
    RUN_TEST(test_argon2id_kdf);
    RUN_TEST(test_merkle_domain_separation_and_exhaustive_proofs);
    RUN_TEST(test_audit_chain_fork_tamper_detection);

    printf("Summary: %d/%d tests passed.\n", g_tests_run - g_tests_failed, g_tests_run);
    return (g_tests_failed == 0) ? 0 : 1;
}
