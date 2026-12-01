/**
 * @file edge_cv_pipeline.cpp
 * @brief Public extern "C" orchestration pipeline for Pro Anchor Edge CV (Phase 2C).
 */

#include "h264_ring_buffer.hpp"
#include "int8_motion_detector.hpp"
#include "odpc_clip_vault.hpp"
#include "rtsp_h264_depacketizer.hpp"
#include "shopy_edge_cv.h"
#include "till_correlator.hpp"

#include <cstring>
#include <memory>
#include <vector>

struct shopy_ecv_pipeline {
    shopy::edge_cv::LockFreeH264RingBuffer ring;
    shopy::edge_cv::RtpH264Depacketizer depacketizer;
    shopy::edge_cv::Int8MotionDetector detector;
    shopy::edge_cv::TillMotionCorrelator correlator;
    shopy::edge_cv::OdpcClipVault vault;
    float motion_threshold{0.55f};
    std::vector<uint8_t> scratch_clip_ram;
    std::vector<shopy::edge_cv::DepacketizedNal> scratch_nals;

    shopy_ecv_pipeline(
        const shopy_ecv_config_t &cfg)
        : ring(cfg.ring_max_frames, cfg.ring_arena_bytes, SHOPY_ECV_RING_WINDOW_MS),
          correlator(cfg.till_correlation_pre_ms, cfg.till_correlation_post_ms),
          vault(
              cfg.duka_id ? cfg.duka_id : "",
              cfg.camera_id ? cfg.camera_id : "",
              cfg.storage_dir ? cfg.storage_dir : "",
              cfg.retention_days,
              cfg.enc_key,
              cfg.ed25519_seckey,
              cfg.ed25519_pubkey,
              cfg.use_chacha20_poly1305),
          motion_threshold(cfg.motion_threshold),
          scratch_clip_ram(cfg.ring_arena_bytes)
    {
    }
};

extern "C" {

shopy_ecv_status_t shopy_ecv_pipeline_create(
    const shopy_ecv_config_t *config,
    const uint8_t *int8_model_blob,
    size_t int8_model_len,
    const uint8_t expected_model_sha256[32],
    shopy_ecv_pipeline_t **out_pipeline)
{
    if (!config || !out_pipeline || !int8_model_blob || !expected_model_sha256) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    *out_pipeline = nullptr;

    if (config->retention_days < SHOPY_ECV_MIN_RETENTION_DAYS ||
        config->retention_days > SHOPY_ECV_MAX_RETENTION_DAYS ||
        config->motion_threshold <= 0.0f || config->motion_threshold > 1.0f ||
        config->ring_arena_bytes < 1024u || config->ring_max_frames < 2u) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    auto pipe = std::make_unique<shopy_ecv_pipeline>(*config);
    if (!pipe->ring.is_valid() || !pipe->vault.is_valid()) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    const shopy_ecv_status_t model_rc = pipe->detector.load_and_verify(
        int8_model_blob, int8_model_len, expected_model_sha256);
    if (model_rc != SHOPY_ECV_OK) {
        return model_rc;
    }

    *out_pipeline = pipe.release();
    return SHOPY_ECV_OK;
}

void shopy_ecv_pipeline_destroy(shopy_ecv_pipeline_t *pipeline)
{
    if (!pipeline) {
        return;
    }
    if (!pipeline->scratch_clip_ram.empty()) {
        shopy_crypto_memzero(pipeline->scratch_clip_ram.data(), pipeline->scratch_clip_ram.size());
    }
    delete pipeline;
}

shopy_ecv_status_t shopy_ecv_ingest_h264_frame(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *annexb_bytes,
    size_t byte_len,
    uint64_t pts_ms,
    bool is_idr)
{
    if (!pipeline) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    return pipeline->ring.push(annexb_bytes, byte_len, pts_ms, is_idr);
}

shopy_ecv_status_t shopy_ecv_ingest_rtp_packet(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *rtp_packet,
    size_t packet_len,
    uint64_t wall_ms)
{
    if (!pipeline) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    const shopy_ecv_status_t rc = pipeline->depacketizer.push_rtp_packet(
        rtp_packet, packet_len, wall_ms, pipeline->scratch_nals);
    if (rc != SHOPY_ECV_OK) {
        return rc;
    }

    for (const auto &nal : pipeline->scratch_nals) {
        const shopy_ecv_status_t push_rc = pipeline->ring.push(
            nal.annexb_bytes.data(), nal.annexb_bytes.size(), nal.pts_ms, nal.is_idr);
        if (push_rc != SHOPY_ECV_OK) {
            return push_rc;
        }
    }
    return SHOPY_ECV_OK;
}

shopy_ecv_status_t shopy_ecv_push_till_event(
    shopy_ecv_pipeline_t *pipeline,
    const shopy_ecv_till_event_t *event)
{
    if (!pipeline || !event) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    pipeline->correlator.push_till_event(*event);
    return SHOPY_ECV_OK;
}

shopy_ecv_status_t shopy_ecv_process_motion_frame(
    shopy_ecv_pipeline_t *pipeline,
    const uint8_t *luma_frame,
    size_t width,
    size_t height,
    uint64_t frame_ts_ms,
    shopy_ecv_bbox_t *detections_out,
    size_t max_detections,
    size_t *num_detections_out,
    shopy_ecv_anomaly_result_t *anomaly_out)
{
    if (!pipeline || !num_detections_out || !anomaly_out) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    std::memset(anomaly_out, 0, sizeof(*anomaly_out));
    *num_detections_out = 0u;

    const shopy_ecv_status_t det_rc = pipeline->detector.detect(
        luma_frame, width, height, pipeline->motion_threshold,
        detections_out, max_detections, *num_detections_out);
    if (det_rc != SHOPY_ECV_OK) {
        return det_rc;
    }

    shopy::edge_cv::CorrelatedAnomaly corr{};
    if (!pipeline->correlator.evaluate(
            frame_ts_ms, detections_out, *num_detections_out,
            pipeline->motion_threshold, corr)) {
        return SHOPY_ECV_OK;
    }

    /* Extract 10-second IDR-aligned H.264 clip window in RAM */
    const uint64_t t_start =
        (frame_ts_ms > SHOPY_ECV_RING_WINDOW_MS) ? (frame_ts_ms - SHOPY_ECV_RING_WINDOW_MS) : 0u;
    size_t clip_len = 0u;
    size_t frame_cnt = 0u;
    uint64_t actual_start = 0u;
    uint64_t actual_end = 0u;

    const shopy_ecv_status_t snap_rc = pipeline->ring.snapshot_window(
        t_start, frame_ts_ms,
        pipeline->scratch_clip_ram.data(), pipeline->scratch_clip_ram.size(),
        clip_len, frame_cnt, actual_start, actual_end);
    if (snap_rc != SHOPY_ECV_OK) {
        return snap_rc;
    }

    anomaly_out->clip_frame_count = frame_cnt;
    return pipeline->vault.seal_and_store_clip(
        corr.event_id, actual_start, actual_end, frame_ts_ms,
        pipeline->scratch_clip_ram.data(), clip_len, *anomaly_out);
}

shopy_ecv_status_t shopy_ecv_purge_expired_clips(
    shopy_ecv_pipeline_t *pipeline,
    uint64_t now_ms,
    const uint64_t *pinned_dispute_event_ids,
    size_t pinned_count,
    size_t *purged_count_out)
{
    if (!pipeline || !purged_count_out) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    return pipeline->vault.purge_expired(
        now_ms, pinned_dispute_event_ids, pinned_count, *purged_count_out);
}

shopy_ecv_status_t shopy_ecv_verify_and_decrypt_clip(
    const char *sealed_clip_path,
    const uint8_t enc_key[32],
    const uint8_t expected_ed25519_pubkey[32],
    uint8_t *plaintext_h264_out,
    size_t plaintext_cap,
    size_t *plaintext_len_out)
{
    if (!plaintext_len_out) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    return shopy::edge_cv::OdpcClipVault::verify_and_decrypt(
        sealed_clip_path, enc_key, expected_ed25519_pubkey,
        plaintext_h264_out, plaintext_cap, *plaintext_len_out);
}

} /* extern "C" */
