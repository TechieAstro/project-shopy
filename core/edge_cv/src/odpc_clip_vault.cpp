/**
 * @file odpc_clip_vault.cpp
 * @brief In-memory AEAD clip encryption, Ed25519 manifest signing, and 14-30 day purge.
 */

#include "odpc_clip_vault.hpp"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <unistd.h>

namespace shopy::edge_cv {

namespace {

constexpr uint8_t kClipMagic[8] = { 'S', 'H', 'O', 'P', 'Y', 'E', 'C', '1' };
constexpr uint32_t kCipherAes256Gcm = 1u;
constexpr uint32_t kCipherChaCha20 = 2u;
/* Header fixed part: magic(8)+ver(4)+cipher(4)+event_id(8)+start(8)+end(8)+created(8)+duka_len(2)+cam_len(2)+ct_len(4) = 56 */
constexpr size_t kFixedHeaderLen = 56u;
constexpr size_t kNonceTagLen = SHOPY_AEAD_NONCE_LEN + SHOPY_AEAD_TAG_LEN; /* 28 */

inline void append_u16_le(std::vector<uint8_t> &v, uint16_t x)
{
    v.push_back(static_cast<uint8_t>(x & 0xffu));
    v.push_back(static_cast<uint8_t>((x >> 8u) & 0xffu));
}

inline void append_u32_le(std::vector<uint8_t> &v, uint32_t x)
{
    v.push_back(static_cast<uint8_t>(x & 0xffu));
    v.push_back(static_cast<uint8_t>((x >> 8u) & 0xffu));
    v.push_back(static_cast<uint8_t>((x >> 16u) & 0xffu));
    v.push_back(static_cast<uint8_t>((x >> 24u) & 0xffu));
}

inline void append_u64_le(std::vector<uint8_t> &v, uint64_t x)
{
    for (size_t i = 0u; i < 8u; ++i) {
        v.push_back(static_cast<uint8_t>((x >> (i * 8u)) & 0xffu));
    }
}

inline uint16_t read_u16_le(const uint8_t *p) noexcept
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8u);
}

inline uint32_t read_u32_le(const uint8_t *p) noexcept
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline uint64_t read_u64_le(const uint8_t *p) noexcept
{
    uint64_t out = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        out |= static_cast<uint64_t>(p[i]) << (i * 8u);
    }
    return out;
}

bool write_all_fd(int fd, const uint8_t *buf, size_t len) noexcept
{
    size_t off = 0u;
    while (off < len) {
        const ssize_t n = ::write(fd, buf + off, len - off);
        if (n <= 0) {
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

} /* namespace */

OdpcClipVault::OdpcClipVault(
    std::string duka_id,
    std::string camera_id,
    std::string storage_dir,
    uint32_t retention_days,
    const uint8_t enc_key[32],
    const uint8_t ed25519_seckey[64],
    const uint8_t ed25519_pubkey[32],
    bool use_chacha20) noexcept
    : duka_id_(std::move(duka_id)),
      camera_id_(std::move(camera_id)),
      storage_dir_(std::move(storage_dir)),
      retention_days_(retention_days),
      use_chacha20_(use_chacha20)
{
    if (duka_id_.empty() || duka_id_.size() > 256u ||
        camera_id_.empty() || camera_id_.size() > 256u ||
        storage_dir_.empty() ||
        retention_days_ < SHOPY_ECV_MIN_RETENTION_DAYS ||
        retention_days_ > SHOPY_ECV_MAX_RETENTION_DAYS ||
        !enc_key || !ed25519_seckey || !ed25519_pubkey) {
        return;
    }
    if (shopy_crypto_init() != SHOPY_CRYPTO_OK) {
        return;
    }

    std::memcpy(enc_key_, enc_key, 32u);
    std::memcpy(ed25519_seckey_, ed25519_seckey, 64u);
    std::memcpy(ed25519_pubkey_, ed25519_pubkey, 32u);

    std::error_code ec;
    std::filesystem::create_directories(storage_dir_, ec);
    if (ec) {
        return;
    }

    merkle_tree_ = shopy_merkle_tree_create(64u);
    if (!merkle_tree_) {
        return;
    }
    valid_ = true;
}

OdpcClipVault::~OdpcClipVault()
{
    shopy_crypto_memzero(enc_key_, sizeof(enc_key_));
    shopy_crypto_memzero(ed25519_seckey_, sizeof(ed25519_seckey_));
    shopy_crypto_memzero(ed25519_pubkey_, sizeof(ed25519_pubkey_));
    shopy_crypto_memzero(prev_leaf_hash_, sizeof(prev_leaf_hash_));
    if (merkle_tree_) {
        shopy_merkle_tree_destroy(merkle_tree_);
        merkle_tree_ = nullptr;
    }
}

bool OdpcClipVault::is_valid() const noexcept
{
    return valid_;
}

shopy_ecv_status_t OdpcClipVault::seal_and_store_clip(
    uint64_t event_id,
    uint64_t clip_start_ms,
    uint64_t clip_end_ms,
    uint64_t created_at_ms,
    uint8_t *plaintext_h264_in_ram,
    size_t plaintext_len,
    shopy_ecv_anomaly_result_t &out_result) noexcept
{
    if (!valid_ || !plaintext_h264_in_ram || plaintext_len == 0u ||
        plaintext_len > UINT32_MAX) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    /* Build AAD + fixed header strictly in RAM */
    std::vector<uint8_t> envelope;
    const size_t aad_len = kFixedHeaderLen + duka_id_.size() + camera_id_.size();
    const size_t total_len = aad_len + kNonceTagLen + plaintext_len + SHOPY_ED25519_SIG_LEN;
    envelope.reserve(total_len);

    envelope.insert(envelope.end(), kClipMagic, kClipMagic + 8u);
    append_u32_le(envelope, 1u);
    append_u32_le(envelope, use_chacha20_ ? kCipherChaCha20 : kCipherAes256Gcm);
    append_u64_le(envelope, event_id);
    append_u64_le(envelope, clip_start_ms);
    append_u64_le(envelope, clip_end_ms);
    append_u64_le(envelope, created_at_ms);
    append_u16_le(envelope, static_cast<uint16_t>(duka_id_.size()));
    append_u16_le(envelope, static_cast<uint16_t>(camera_id_.size()));
    append_u32_le(envelope, static_cast<uint32_t>(plaintext_len));
    envelope.insert(envelope.end(), duka_id_.begin(), duka_id_.end());
    envelope.insert(envelope.end(), camera_id_.begin(), camera_id_.end());

    const size_t nonce_off = envelope.size();
    envelope.resize(total_len);
    uint8_t *nonce_ptr = envelope.data() + nonce_off;
    uint8_t *tag_ptr = nonce_ptr + SHOPY_AEAD_NONCE_LEN;
    uint8_t *ct_ptr = tag_ptr + SHOPY_AEAD_TAG_LEN;
    uint8_t *sig_ptr = ct_ptr + plaintext_len;

    if (shopy_crypto_random_bytes(nonce_ptr, SHOPY_AEAD_NONCE_LEN) != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(plaintext_h264_in_ram, plaintext_len);
        return SHOPY_ECV_ERR_CRYPTO;
    }

    const shopy_crypto_status_t enc_rc = use_chacha20_
        ? shopy_chacha20poly1305_encrypt(
              enc_key_, nonce_ptr, envelope.data(), aad_len,
              plaintext_h264_in_ram, plaintext_len, ct_ptr, tag_ptr)
        : shopy_aes256gcm_encrypt(
              enc_key_, nonce_ptr, envelope.data(), aad_len,
              plaintext_h264_in_ram, plaintext_len, ct_ptr, tag_ptr);

    /* Immediately zero plaintext clip in RAM regardless of encryption outcome */
    shopy_crypto_memzero(plaintext_h264_in_ram, plaintext_len);
    if (enc_rc != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(envelope.data(), envelope.size());
        return SHOPY_ECV_ERR_CRYPTO;
    }

    /* Ed25519 manifest signature over entire authenticated envelope before sig_ptr */
    const size_t signed_len = total_len - SHOPY_ED25519_SIG_LEN;
    if (shopy_ed25519_sign_manifest(
            SHOPY_DOMAIN_EDGE_CV_CLIP, envelope.data(), signed_len,
            ed25519_seckey_, sig_ptr) != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(envelope.data(), envelope.size());
        return SHOPY_ECV_ERR_CRYPTO;
    }

    /* Record chained Merkle audit leaf */
    audit_seq_ += 1u;
    uint8_t leaf_hash[32];
    if (shopy_merkle_hash_audit_entry(
            audit_seq_, prev_leaf_hash_, envelope.data(), signed_len, leaf_hash) != SHOPY_CRYPTO_OK ||
        shopy_merkle_tree_append_leaf_hash(merkle_tree_, leaf_hash, nullptr) != SHOPY_CRYPTO_OK) {
        shopy_crypto_memzero(envelope.data(), envelope.size());
        return SHOPY_ECV_ERR_CRYPTO;
    }
    std::memcpy(prev_leaf_hash_, leaf_hash, 32u);

    /* Write ONLY sealed ciphertext envelope to microSD directory (0600 permissions) */
    const std::string filename =
        "clip_" + std::to_string(created_at_ms) + "_ev" + std::to_string(event_id) + ".shopyenc";
    const std::filesystem::path full_path = std::filesystem::path(storage_dir_) / filename;

    const int fd = ::open(full_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        shopy_crypto_memzero(envelope.data(), envelope.size());
        return SHOPY_ECV_ERR_IO;
    }
    const bool ok_w = write_all_fd(fd, envelope.data(), envelope.size()) && (::fsync(fd) == 0);
    ::close(fd);
    shopy_crypto_memzero(envelope.data(), envelope.size());
    if (!ok_w) {
        return SHOPY_ECV_ERR_IO;
    }

    out_result.anomaly_triggered = true;
    out_result.event_id = event_id;
    out_result.clip_start_ms = clip_start_ms;
    out_result.clip_end_ms = clip_end_ms;
    out_result.encrypted_bytes = total_len;
    std::memcpy(out_result.merkle_leaf_hash, leaf_hash, 32u);
    std::snprintf(
        out_result.sealed_clip_path, sizeof(out_result.sealed_clip_path),
        "%s", full_path.c_str());

    return SHOPY_ECV_OK;
}

shopy_ecv_status_t OdpcClipVault::purge_expired(
    uint64_t now_ms,
    const uint64_t *pinned_event_ids,
    size_t pinned_count,
    size_t &purged_count_out) noexcept
{
    purged_count_out = 0u;
    if (!valid_ || (pinned_count > 0u && !pinned_event_ids)) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    const uint64_t ttl_ms = static_cast<uint64_t>(retention_days_) * 86400000ULL;
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(storage_dir_, ec)) {
        if (ec) {
            return SHOPY_ECV_ERR_IO;
        }
        if (!entry.is_regular_file() || entry.path().extension() != ".shopyenc") {
            continue;
        }

        const int fd = ::open(entry.path().c_str(), O_RDONLY);
        if (fd < 0) {
            continue;
        }
        uint8_t hdr[kFixedHeaderLen];
        const ssize_t rd = ::read(fd, hdr, sizeof(hdr));
        ::close(fd);

        if (rd != static_cast<ssize_t>(sizeof(hdr)) ||
            std::memcmp(hdr, kClipMagic, 8u) != 0) {
            continue;
        }

        const uint64_t ev_id = read_u64_le(hdr + 16u);
        const uint64_t created_ms = read_u64_le(hdr + 40u);

        bool is_pinned = false;
        for (size_t i = 0u; i < pinned_count; ++i) {
            if (pinned_event_ids[i] == ev_id) {
                is_pinned = true;
                break;
            }
        }
        if (is_pinned) {
            continue;
        }

        if (now_ms > created_ms && (now_ms - created_ms) >= ttl_ms) {
            if (std::filesystem::remove(entry.path(), ec) && !ec) {
                audit_seq_ += 1u;
                uint8_t leaf_hash[32];
                (void)shopy_merkle_hash_audit_entry(
                    audit_seq_, prev_leaf_hash_, hdr, sizeof(hdr), leaf_hash);
                (void)shopy_merkle_tree_append_leaf_hash(merkle_tree_, leaf_hash, nullptr);
                std::memcpy(prev_leaf_hash_, leaf_hash, 32u);
                purged_count_out += 1u;
            }
        }
    }

    return SHOPY_ECV_OK;
}

shopy_ecv_status_t OdpcClipVault::verify_and_decrypt(
    const char *sealed_clip_path,
    const uint8_t enc_key[32],
    const uint8_t expected_ed25519_pubkey[32],
    uint8_t *plaintext_h264_out,
    size_t plaintext_cap,
    size_t &plaintext_len_out) noexcept
{
    plaintext_len_out = 0u;
    if (!sealed_clip_path || !enc_key || !expected_ed25519_pubkey || !plaintext_h264_out) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    std::error_code ec;
    const uintmax_t fsize = std::filesystem::file_size(sealed_clip_path, ec);
    if (ec || fsize < kFixedHeaderLen + kNonceTagLen + SHOPY_ED25519_SIG_LEN ||
        fsize > 64u * 1024u * 1024u) {
        return SHOPY_ECV_ERR_IO;
    }

    std::vector<uint8_t> buf(static_cast<size_t>(fsize));
    const int fd = ::open(sealed_clip_path, O_RDONLY);
    if (fd < 0) {
        return SHOPY_ECV_ERR_IO;
    }
    size_t off = 0u;
    while (off < buf.size()) {
        const ssize_t n = ::read(fd, buf.data() + off, buf.size() - off);
        if (n <= 0) {
            ::close(fd);
            return SHOPY_ECV_ERR_IO;
        }
        off += static_cast<size_t>(n);
    }
    ::close(fd);

    if (std::memcmp(buf.data(), kClipMagic, 8u) != 0) {
        return SHOPY_ECV_ERR_PARSE;
    }
    const uint32_t ver = read_u32_le(buf.data() + 8u);
    const uint32_t cipher_id = read_u32_le(buf.data() + 12u);
    const uint16_t duka_len = read_u16_le(buf.data() + 48u);
    const uint16_t cam_len = read_u16_le(buf.data() + 50u);
    const uint32_t ct_len = read_u32_le(buf.data() + 52u);

    const size_t aad_len = kFixedHeaderLen + duka_len + cam_len;
    const size_t expected_total = aad_len + kNonceTagLen + ct_len + SHOPY_ED25519_SIG_LEN;
    if (ver != 1u || (cipher_id != kCipherAes256Gcm && cipher_id != kCipherChaCha20) ||
        expected_total != buf.size() || ct_len == 0u) {
        return SHOPY_ECV_ERR_PARSE;
    }
    if (ct_len > plaintext_cap) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    const size_t signed_len = buf.size() - SHOPY_ED25519_SIG_LEN;
    const uint8_t *sig_ptr = buf.data() + signed_len;
    if (shopy_ed25519_verify_manifest(
            SHOPY_DOMAIN_EDGE_CV_CLIP, buf.data(), signed_len,
            expected_ed25519_pubkey, sig_ptr) != SHOPY_CRYPTO_OK) {
        return SHOPY_ECV_ERR_CRYPTO;
    }

    const uint8_t *nonce_ptr = buf.data() + aad_len;
    const uint8_t *tag_ptr = nonce_ptr + SHOPY_AEAD_NONCE_LEN;
    const uint8_t *ct_ptr = tag_ptr + SHOPY_AEAD_TAG_LEN;

    const shopy_crypto_status_t dec_rc = (cipher_id == kCipherChaCha20)
        ? shopy_chacha20poly1305_decrypt(
              enc_key, nonce_ptr, buf.data(), aad_len, ct_ptr, ct_len, tag_ptr, plaintext_h264_out)
        : shopy_aes256gcm_decrypt(
              enc_key, nonce_ptr, buf.data(), aad_len, ct_ptr, ct_len, tag_ptr, plaintext_h264_out);

    shopy_crypto_memzero(buf.data(), buf.size());
    if (dec_rc != SHOPY_CRYPTO_OK) {
        return SHOPY_ECV_ERR_CRYPTO;
    }

    plaintext_len_out = ct_len;
    return SHOPY_ECV_OK;
}

} /* namespace shopy::edge_cv */
