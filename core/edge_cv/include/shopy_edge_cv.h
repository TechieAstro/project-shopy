/**
 * @file shopy_edge_cv.h
 * @brief Project SHOPY Pro Anchor Edge CV & ODPC Recorded Media ABI (Phase 2C).
 *
 * Enforces November 2025 ODPC Recorded Media Rules in native C++23:
 *  - Zero biometric facial recognition (architecturally excluded & rejected).
 *  - Volatile RAM-only 10-second H.264 SPSC lock-free ring buffer.
 *  - Till-drawer GPIO/serial correlation with quantized INT8 shelf-motion inference.
 *  - Immediate in-memory AEAD encryption + Ed25519 manifest signing via crypto_vault
 *    prior to any microSD disk write.
 *  - Automated 14-to-30 day rolling microSD purge with Merkle audit proof.
 */

#ifndef SHOPY_EDGE_CV_H
#define SHOPY_EDGE_CV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
#  define SHOPY_ECV_API __declspec(dllexport)
#elif defined(__GNUC__) && __GNUC__ >= 4
#  define SHOPY_ECV_API __attribute__((visibility("default")))
#else
#  define SHOPY_ECV_API
#endif

/** ODPC November 2025 retention bounds (days) & 10-second clip duration. */
enum {
    SHOPY_ECV_RING_WINDOW_MS      = 10000u,
    SHOPY_ECV_MIN_RETENTION_DAYS  = 14u,
    SHOPY_ECV_MAX_RETENTION_DAYS  = 30u,
    SHOPY_ECV_MAX_DETECTIONS      = 32u,
    SHOPY_ECV_FRAME_WIDTH         = 160u,
    SHOPY_ECV_FRAME_HEIGHT        = 120u
};

/** Status codes returned by edge_cv functions. */
typedef enum shopy_ecv_status {
    SHOPY_ECV_OK                    =  0,
    SHOPY_ECV_ERR_INVALID_ARG       = -1,
    SHOPY_ECV_ERR_OUT_OF_MEMORY     = -2,
    SHOPY_ECV_ERR_RING_FULL         = -3,
    SHOPY_ECV_ERR_NO_KEYFRAME       = -4,
    SHOPY_ECV_ERR_PARSE             = -5,
    SHOPY_ECV_ERR_BIOMETRIC_BANNED  = -6,
    SHOPY_ECV_ERR_MODEL_UNTRUSTED   = -7,
    SHOPY_ECV_ERR_CRYPTO            = -8,
    SHOPY_ECV_ERR_IO                = -9
} shopy_ecv_status_t;

/** Allowed non-biometric detection classes. Biometric classes are forbidden. */
typedef enum shopy_ecv_class_id {
    SHOPY_ECV_CLASS_SHELF_MOTION    = 1u,
    SHOPY_ECV_CLASS_HAND_REACH      = 2u,
    SHOPY_ECV_CLASS_TILL_ACTIVITY   = 3u,
    SHOPY_ECV_CLASS_FACE_BIOMETRIC  = 99u /**< Rejected by ODPC policy gate */
} shopy_ecv_class_id_t;

/** Quantized INT8 bounding box detection output. */
typedef struct shopy_ecv_bbox {
    float x_min;       /**< Normalized [0.0, 1.0] */
    float y_min;       /**< Normalized [0.0, 1.0] */
    float x_max;       /**< Normalized [0.0, 1.0] */
    float y_max;       /**< Normalized [0.0, 1.0] */
    float confidence;  /**< [0.0, 1.0] */
    uint32_t class_id; /**< shopy_ecv_class_id_t */
} shopy_ecv_bbox_t;

/** Hardware till-drawer trigger event. */
typedef struct shopy_ecv_till_event {
    uint64_t event_id;
    uint64_t timestamp_ms;
    bool pos_sale_authorized; /**< True if paired with a scanned POS transaction */
} shopy_ecv_till_event_t;

/** Configuration for an edge_cv Pro Anchor pipeline instance. */
typedef struct shopy_ecv_config {
    const char *duka_id;
    const char *camera_id;
    const char *storage_dir;
    uint32_t retention_days;          /**< Must be in [14, 30] */
    uint32_t till_correlation_pre_ms; /**< e.g., 3000 ms before till open */
    uint32_t till_correlation_post_ms;/**< e.g., 7000 ms after till open */
    float motion_threshold;           /**< Minimum detection confidence [0, 1] */
    size_t ring_arena_bytes;          /**< RAM budget for 10s H.264 ring */
    size_t ring_max_frames;           /**< Slot count for 10s H.264 ring */
    uint8_t enc_key[32];              /**< AEAD content-encryption key (or KEK) */
    uint8_t ed25519_seckey[64];       /**< Duka device Ed25519 signing key */
    uint8_t ed25519_pubkey[32];       /**< Duka device Ed25519 public key */
    bool use_chacha20_poly1305;       /**< false => AES-256-GCM, true => ChaCha20-Poly1305 */
} shopy_ecv_config_t;

/** Result of evaluating an anomaly correlation tick. */
typedef struct shopy_ecv_anomaly_result {
    bool anomaly_triggered;
    uint64_t event_id;
    uint64_t clip_start_ms;
    uint64_t clip_end_ms;
    size_t clip_frame_count;
    size_t encrypted_bytes;
    uint8_t merkle_leaf_hash[32];
    char sealed_clip_path[512];
} shopy_ecv_anomaly_result_t;

/** Opaque Pro Anchor edge CV pipeline handle. */
typedef struct shopy_ecv_pipeline shopy_ecv_pipeline_t;

/**
 * @brief Create a Pro Anchor edge CV pipeline enforcing ODPC Nov 2025 constraints.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_pipeline_create(
    const shopy_ecv_config_t *config,
    const uint8_t *int8_model_blob,
    size_t int8_model_len,
    const uint8_t expected_model_sha256[32],
    shopy_ecv_pipeline_t **out_pipeline);

/**
 * @brief Destroy pipeline and securely zeroize all RAM ring buffers and keys.
 */
SHOPY_ECV_API void shopy_ecv_pipeline_destroy(shopy_ecv_pipeline_t *pipeline);

/**
 * @brief Ingest an Annex-B H.264 frame into the lock-free 10-second RAM ring buffer.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_ingest_h264_frame(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *annexb_bytes,
    size_t byte_len,
    uint64_t pts_ms,
    bool is_idr);

/**
 * @brief Ingest an RFC 2326 interleaved TCP / RFC 6184 RTP H.264 packet.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_ingest_rtp_packet(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *rtp_packet,
    size_t packet_len,
    uint64_t wall_ms);

/**
 * @brief Record a hardware GPIO/serial till-drawer event.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_push_till_event(
    shopy_ecv_pipeline_t *pipeline,
    const shopy_ecv_till_event_t *event);

/**
 * @brief Run INT8 shelf-motion inference on an INT8 grayscale/RGB frame, correlate
 *        with till-drawer events, and if anomalous, immediately encrypt & sign the
 *        10-second RAM clip to microSD with zero plaintext disk writes.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_process_motion_frame(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *luma_frame,
    size_t width,
    size_t height,
    uint64_t frame_ts_ms,
    shopy_ecv_bbox_t *detections_out,
    size_t max_detections,
    size_t *num_detections_out,
    shopy_ecv_anomaly_result_t *anomaly_out);

/**
 * @brief Run automated 14-to-30 day rolling purge over sealed clips on microSD,
 *        preserving only clips pinned by active tripartite_disputes event IDs.
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_purge_expired_clips(
    shopy_ecv_pipeline_t *pipeline,
    uint64_t now_ms,
    const uint64_t *pinned_dispute_event_ids,
    size_t pinned_count,
    size_t *purged_count_out);

/**
 * @brief Decrypt and verify Ed25519 signature + AEAD tag of a sealed .shopyenc clip
 *        in memory (for Ward Control Tower authorized audit & test verification).
 */
SHOPY_ECV_API shopy_ecv_status_t shopy_ecv_verify_and_decrypt_clip(
    const char *sealed_clip_path,
    const uint8_t enc_key[32],
    const uint8_t expected_ed25519_pubkey[32],
    uint8_t *plaintext_h264_out,
    size_t plaintext_cap,
    size_t *plaintext_len_out);

#ifdef __cplusplus
}
#endif

#endif /* SHOPY_EDGE_CV_H */
