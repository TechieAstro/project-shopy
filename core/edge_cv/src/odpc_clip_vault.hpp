/**
 * @file odpc_clip_vault.hpp
 * @brief ODPC Nov 2025 encrypted clip storage, Ed25519 manifest signing, Merkle audit, and 14-30d purge.
 */

#ifndef SHOPY_ODPC_CLIP_VAULT_HPP
#define SHOPY_ODPC_CLIP_VAULT_HPP

#include "shopy_crypto_vault.h"
#include "shopy_edge_cv.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shopy::edge_cv {

class OdpcClipVault {
public:
    OdpcClipVault(
        std::string duka_id,
        std::string camera_id,
        std::string storage_dir,
        uint32_t retention_days,
        const uint8_t enc_key[32],
        const uint8_t ed25519_seckey[64],
        const uint8_t ed25519_pubkey[32],
        bool use_chacha20) noexcept;
    ~OdpcClipVault();

    [[nodiscard]] bool is_valid() const noexcept;

    /**
     * @brief Encrypt plaintext H.264 clip strictly in RAM, zero plaintext, sign Ed25519 manifest,
     *        record Merkle audit leaf, and write sealed .shopyenc envelope atomically to disk.
     */
    shopy_ecv_status_t seal_and_store_clip(
        uint64_t event_id,
        uint64_t clip_start_ms,
        uint64_t clip_end_ms,
        uint64_t created_at_ms,
        uint8_t *plaintext_h264_in_ram,
        size_t plaintext_len,
        shopy_ecv_anomaly_result_t &out_result) noexcept;

    /**
     * @brief Enforce automated 14-to-30 day rolling purge on microSD clips,
     *        preserving only clips pinned by active tripartite_disputes event IDs.
     */
    shopy_ecv_status_t purge_expired(
        uint64_t now_ms,
        const uint64_t *pinned_event_ids,
        size_t pinned_count,
        size_t &purged_count_out) noexcept;

    static shopy_ecv_status_t verify_and_decrypt(
        const char *sealed_clip_path,
        const uint8_t enc_key[32],
        const uint8_t expected_ed25519_pubkey[32],
        uint8_t *plaintext_h264_out,
        size_t plaintext_cap,
        size_t &plaintext_len_out) noexcept;

private:
    std::string duka_id_;
    std::string camera_id_;
    std::string storage_dir_;
    uint32_t retention_days_{14u};
    uint8_t enc_key_[32]{};
    uint8_t ed25519_seckey_[64]{};
    uint8_t ed25519_pubkey_[32]{};
    bool use_chacha20_{false};
    bool valid_{false};

    shopy_merkle_tree_t *merkle_tree_{nullptr};
    uint64_t audit_seq_{0u};
    uint8_t prev_leaf_hash_[32]{};
};

} /* namespace shopy::edge_cv */

#endif /* SHOPY_ODPC_CLIP_VAULT_HPP */
