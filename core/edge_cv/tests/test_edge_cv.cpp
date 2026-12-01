/**
 * @file test_edge_cv.cpp
 * @brief Comprehensive C++23 tests for /core/edge_cv/ (Phase 2C).
 */

#include "shopy_crypto_vault.h"
#include "shopy_edge_cv.h"

#include "../src/h264_ring_buffer.hpp"
#include "../src/int8_motion_detector.hpp"
#include "../src/rtsp_h264_depacketizer.hpp"
#include "../src/till_correlator.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

int g_tests_run = 0;
int g_tests_failed = 0;

#define ASSERT_TRUE(cond)                                                       \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);\
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define ASSERT_EQ_INT(expected, actual)                                         \
    do {                                                                        \
        long long _e = (long long)(expected);                                   \
        long long _a = (long long)(actual);                                     \
        if (_e != _a) {                                                         \
            std::fprintf(stderr, "FAIL %s:%d: expected %lld, got %lld (%s)\n",  \
                         __FILE__, __LINE__, _e, _a, #actual);                  \
            return 1;                                                           \
        }                                                                       \
    } while (0)

#define RUN_TEST(fn)                                                            \
    do {                                                                        \
        g_tests_run += 1;                                                       \
        if ((fn)() != 0) {                                                      \
            std::fprintf(stderr, "[FAIL] %s\n", #fn);                           \
            g_tests_failed += 1;                                                \
        } else {                                                                \
            std::printf("[PASS] %s\n", #fn);                                    \
        }                                                                       \
    } while (0)

shopy::edge_cv::Int8ModelWeights make_calibrated_shelf_weights(uint32_t class_id)
{
    shopy::edge_cv::Int8ModelWeights w{};
    w.num_classes = 1u;
    w.class_ids = { class_id, 0u, 0u, 0u };
    w.in_zero_point = 0;
    w.out_scale_num = 1;
    w.out_scale_shift = 7u; /* / 128 per layer */
    w.conv1_kernel.fill(8);
    w.conv1_bias = 0;
    w.conv2_kernel.fill(32);
    w.conv2_bias = 0;
    return w;
}

std::vector<uint8_t> make_synthetic_annexb_frame(uint64_t pts_ms, bool is_idr, size_t payload_bytes)
{
    std::vector<uint8_t> out(4u + payload_bytes, 0x5au);
    out[0] = 0x00u;
    out[1] = 0x00u;
    out[2] = 0x00u;
    out[3] = 0x01u;
    out[4] = is_idr ? 0x65u : 0x41u; /* NAL type 5 (IDR) or 1 (non-IDR slice) */
    if (payload_bytes >= 9u) {
        std::memcpy(out.data() + 5u, &pts_ms, sizeof(pts_ms));
    }
    return out;
}

std::filesystem::path make_temp_storage_dir(const char *suffix)
{
    const std::filesystem::path p =
        std::filesystem::temp_directory_path() /
        ("shopy_ecv_" + std::to_string(::getpid()) + "_" + suffix);
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
    std::filesystem::create_directories(p, ec);
    return p;
}

int test_ring_buffer_window_wrap_and_spsc()
{
    shopy::edge_cv::LockFreeH264RingBuffer ring(128u, 16384u, 10000u);
    ASSERT_TRUE(ring.is_valid());

    /* Push 25 seconds of 250ms frames (IDR every 2000ms), forcing both time eviction & arena wrap */
    for (uint64_t t = 1000u; t <= 25000u; t += 250u) {
        const bool is_idr = ((t % 2000u) == 0u);
        const auto frame = make_synthetic_annexb_frame(t, is_idr, 220u);
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            ring.push(frame.data(), frame.size(), t, is_idr));
    }

    std::vector<uint8_t> snap(16384u);
    size_t out_len = 0u;
    size_t out_frames = 0u;
    uint64_t act_start = 0u;
    uint64_t act_end = 0u;

    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        ring.snapshot_window(15000u, 25000u, snap.data(), snap.size(),
                             out_len, out_frames, act_start, act_end));
    ASSERT_TRUE(out_len > 0u);
    /* Frames [15000..25000] retained; first IDR in window is at 16000 ms => 37 frames */
    ASSERT_EQ_INT(37, out_frames);
    ASSERT_EQ_INT(16000, act_start);
    ASSERT_EQ_INT(25000, act_end);
    /* Verify snapshot starts with Annex-B IDR start code + NAL 0x65 */
    ASSERT_EQ_INT(0x00, snap[0]);
    ASSERT_EQ_INT(0x00, snap[1]);
    ASSERT_EQ_INT(0x00, snap[2]);
    ASSERT_EQ_INT(0x01, snap[3]);
    ASSERT_EQ_INT(0x65, snap[4]);

    /* Concurrent SPSC producer & consumer threads under ASan/Valgrind */
    shopy::edge_cv::LockFreeH264RingBuffer mt_ring(256u, 65536u, 10000u);
    std::atomic<bool> producer_done{false};
    std::atomic<size_t> valid_snapshots{0u};

    std::thread prod([&]() {
        for (uint64_t i = 1u; i <= 400u; ++i) {
            const uint64_t pts = i * 50u;
            const bool idr = ((i % 10u) == 1u);
            const auto f = make_synthetic_annexb_frame(pts, idr, 128u);
            (void)mt_ring.push(f.data(), f.size(), pts, idr);
        }
        producer_done.store(true, std::memory_order_release);
    });

    std::thread cons([&]() {
        std::vector<uint8_t> c_buf(65536u);
        while (!producer_done.load(std::memory_order_acquire)) {
            size_t len = 0u, fc = 0u;
            uint64_t s = 0u, e = 0u;
            if (mt_ring.snapshot_window(0u, 100000u, c_buf.data(), c_buf.size(),
                                        len, fc, s, e) == SHOPY_ECV_OK) {
                if (len > 4u && c_buf[3] == 0x01u) {
                    valid_snapshots.fetch_add(1u, std::memory_order_relaxed);
                }
            }
        }
    });

    prod.join();
    cons.join();
    ASSERT_TRUE(mt_ring.current_frame_count() > 0u);
    (void)valid_snapshots;
    return 0;
}

int test_rtsp_rtp_depacketizer()
{
    shopy::edge_cv::RtpH264Depacketizer dep;
    std::vector<shopy::edge_cv::DepacketizedNal> nals;

    /* 1. RTSP RFC 2326 interleaved TCP header */
    const uint8_t tcp_hdr[4] = { '$', 0x00u, 0x01u, 0x2cu };
    uint8_t ch = 99u;
    uint16_t plen = 0u;
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy::edge_cv::RtpH264Depacketizer::parse_rtsp_interleaved_header(tcp_hdr, 4u, ch, plen));
    ASSERT_EQ_INT(0, ch);
    ASSERT_EQ_INT(300, plen);

    /* 2. STAP-A (type 24) containing SPS (type 7) + PPS (type 8) */
    std::vector<uint8_t> rtp_stapa(12u, 0u);
    rtp_stapa[0] = 0x80u; /* V=2 */
    rtp_stapa[1] = 96u;
    rtp_stapa.push_back(0x78u); /* STAP-A type 24 */
    rtp_stapa.push_back(0x00u); rtp_stapa.push_back(0x03u);
    rtp_stapa.push_back(0x67u); rtp_stapa.push_back(0x42u); rtp_stapa.push_back(0xe0u);
    rtp_stapa.push_back(0x00u); rtp_stapa.push_back(0x02u);
    rtp_stapa.push_back(0x68u); rtp_stapa.push_back(0xceu);

    ASSERT_EQ_INT(SHOPY_ECV_OK, dep.push_rtp_packet(rtp_stapa.data(), rtp_stapa.size(), 1000u, nals));
    ASSERT_EQ_INT(2, nals.size());
    ASSERT_EQ_INT(7, nals[0].nal_type);
    ASSERT_TRUE(nals[0].is_idr);
    ASSERT_EQ_INT(8, nals[1].nal_type);

    /* 3. FU-A fragmented IDR (type 5) across 3 RTP packets */
    const uint8_t frag1[] = { 0x80u, 96u, 0,0, 0,0,0,0, 0,0,0,0, 0x7cu, 0x85u, 0xaa, 0xbb };
    const uint8_t frag2[] = { 0x80u, 96u, 0,0, 0,0,0,0, 0,0,0,0, 0x7cu, 0x05u, 0xcc };
    const uint8_t frag3[] = { 0x80u, 96u, 0,0, 0,0,0,0, 0,0,0,0, 0x7cu, 0x45u, 0xdd, 0xee };

    ASSERT_EQ_INT(SHOPY_ECV_OK, dep.push_rtp_packet(frag1, sizeof(frag1), 1033u, nals));
    ASSERT_EQ_INT(0, nals.size());
    ASSERT_EQ_INT(SHOPY_ECV_OK, dep.push_rtp_packet(frag2, sizeof(frag2), 1033u, nals));
    ASSERT_EQ_INT(0, nals.size());
    ASSERT_EQ_INT(SHOPY_ECV_OK, dep.push_rtp_packet(frag3, sizeof(frag3), 1033u, nals));
    ASSERT_EQ_INT(1, nals.size());
    ASSERT_EQ_INT(5, nals[0].nal_type);
    ASSERT_TRUE(nals[0].is_idr);
    const uint8_t expected_idr[] = { 0,0,0,1, 0x65u, 0xaa, 0xbb, 0xcc, 0xdd, 0xee };
    ASSERT_EQ_INT(sizeof(expected_idr), nals[0].annexb_bytes.size());
    ASSERT_TRUE(std::memcmp(expected_idr, nals[0].annexb_bytes.data(), sizeof(expected_idr)) == 0);

    /* 4. Reject malformed packets (bad version, truncated) */
    uint8_t bad_rtp[13] = { 0x40u }; /* V=1 */
    ASSERT_EQ_INT(SHOPY_ECV_ERR_PARSE, dep.push_rtp_packet(bad_rtp, sizeof(bad_rtp), 1050u, nals));
    ASSERT_EQ_INT(SHOPY_ECV_ERR_PARSE, dep.push_rtp_packet(bad_rtp, 5u, 1050u, nals));
    return 0;
}

int test_int8_model_gate_and_inference()
{
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_init());
    const std::filesystem::path dir = make_temp_storage_dir("model_gate");

    uint8_t enc_key[32];
    uint8_t pub[32];
    uint8_t sec[64];
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(enc_key, sizeof(enc_key)));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_generate(pub, sec));

    shopy_ecv_config_t cfg{};
    cfg.duka_id = "duka-zim-019";
    cfg.camera_id = "cam-till-01";
    cfg.storage_dir = dir.c_str();
    cfg.retention_days = 14u;
    cfg.till_correlation_pre_ms = 3000u;
    cfg.till_correlation_post_ms = 7000u;
    cfg.motion_threshold = 0.55f;
    cfg.ring_arena_bytes = 32768u;
    cfg.ring_max_frames = 128u;
    std::memcpy(cfg.enc_key, enc_key, 32u);
    std::memcpy(cfg.ed25519_seckey, sec, 64u);
    std::memcpy(cfg.ed25519_pubkey, pub, 32u);

    /* 1. Reject biometric model class (ODPC Nov 2025 ban) */
    const auto bio_blob = shopy::edge_cv::Int8MotionDetector::serialize_model(
        make_calibrated_shelf_weights(SHOPY_ECV_CLASS_FACE_BIOMETRIC));
    uint8_t bio_sha[32];
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(bio_blob.data(), bio_blob.size(), bio_sha));
    shopy_ecv_pipeline_t *bad_pipe = nullptr;
    ASSERT_EQ_INT(
        SHOPY_ECV_ERR_BIOMETRIC_BANNED,
        shopy_ecv_pipeline_create(&cfg, bio_blob.data(), bio_blob.size(), bio_sha, &bad_pipe));
    ASSERT_TRUE(bad_pipe == nullptr);

    /* 2. Reject untrusted model SHA-256 */
    const auto good_blob = shopy::edge_cv::Int8MotionDetector::serialize_model(
        make_calibrated_shelf_weights(SHOPY_ECV_CLASS_SHELF_MOTION));
    uint8_t good_sha[32];
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(good_blob.data(), good_blob.size(), good_sha));
    uint8_t wrong_sha[32];
    std::memcpy(wrong_sha, good_sha, 32u);
    wrong_sha[0] ^= 0x01u;
    ASSERT_EQ_INT(
        SHOPY_ECV_ERR_MODEL_UNTRUSTED,
        shopy_ecv_pipeline_create(&cfg, good_blob.data(), good_blob.size(), wrong_sha, &bad_pipe));

    /* 3. Reject retention_days outside [14, 30] */
    cfg.retention_days = 13u;
    ASSERT_EQ_INT(
        SHOPY_ECV_ERR_INVALID_ARG,
        shopy_ecv_pipeline_create(&cfg, good_blob.data(), good_blob.size(), good_sha, &bad_pipe));
    cfg.retention_days = 31u;
    ASSERT_EQ_INT(
        SHOPY_ECV_ERR_INVALID_ARG,
        shopy_ecv_pipeline_create(&cfg, good_blob.data(), good_blob.size(), good_sha, &bad_pipe));
    cfg.retention_days = 14u;

    /* 4. Valid creation + deterministic synthetic INT8 motion detection */
    shopy_ecv_pipeline_t *pipe = nullptr;
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy_ecv_pipeline_create(&cfg, good_blob.data(), good_blob.size(), good_sha, &pipe));
    ASSERT_TRUE(pipe != nullptr);

    std::vector<uint8_t> frame0(SHOPY_ECV_FRAME_WIDTH * SHOPY_ECV_FRAME_HEIGHT, 40u);
    std::vector<uint8_t> frame1 = frame0;
    std::vector<uint8_t> frame2 = frame0;
    /* Insert shelf-hand motion patch in top-right shelf quadrant */
    for (size_t y = 20u; y < 56u; ++y) {
        for (size_t x = 96u; x < 140u; ++x) {
            frame2[y * SHOPY_ECV_FRAME_WIDTH + x] = 240u;
        }
    }

    shopy_ecv_bbox_t boxes[SHOPY_ECV_MAX_DETECTIONS]{};
    size_t num_det = 99u;
    shopy_ecv_anomaly_result_t res{};

    /* Frame 0 initializes background */
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy_ecv_process_motion_frame(
            pipe, frame0.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
            1000u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
    ASSERT_EQ_INT(0, num_det);

    /* Frame 1 identical -> 0 detections */
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy_ecv_process_motion_frame(
            pipe, frame1.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
            1100u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
    ASSERT_EQ_INT(0, num_det);

    /* Frame 2 shelf-motion patch -> positive INT8 detections inside shelf patch */
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy_ecv_process_motion_frame(
            pipe, frame2.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
            1200u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
    ASSERT_TRUE(num_det >= 1u);
    ASSERT_EQ_INT(SHOPY_ECV_CLASS_SHELF_MOTION, boxes[0].class_id);
    ASSERT_TRUE(boxes[0].confidence >= 0.55f);
    ASSERT_TRUE(!res.anomaly_triggered); /* no till open event yet */

    shopy_ecv_pipeline_destroy(pipe);
    shopy_crypto_memzero(enc_key, sizeof(enc_key));
    shopy_crypto_memzero(sec, sizeof(sec));
    std::filesystem::remove_all(dir);
    return 0;
}

int test_e2e_till_correlation_and_odpc_vault()
{
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_init());

    for (int cipher_mode = 0; cipher_mode < 2; ++cipher_mode) {
        const std::filesystem::path dir =
            make_temp_storage_dir(cipher_mode == 0 ? "e2e_gcm" : "e2e_chacha");

        uint8_t enc_key[32];
        uint8_t pub[32];
        uint8_t sec[64];
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(enc_key, sizeof(enc_key)));
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_generate(pub, sec));

        const auto model_blob = shopy::edge_cv::Int8MotionDetector::serialize_model(
            make_calibrated_shelf_weights(SHOPY_ECV_CLASS_SHELF_MOTION));
        uint8_t model_sha[32];
        ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(model_blob.data(), model_blob.size(), model_sha));

        shopy_ecv_config_t cfg{};
        cfg.duka_id = "duka-zim-077";
        cfg.camera_id = "cam-pro-01";
        cfg.storage_dir = dir.c_str();
        cfg.retention_days = 21u;
        cfg.till_correlation_pre_ms = 3000u;
        cfg.till_correlation_post_ms = 7000u;
        cfg.motion_threshold = 0.55f;
        cfg.ring_arena_bytes = 65536u;
        cfg.ring_max_frames = 256u;
        cfg.use_chacha20_poly1305 = (cipher_mode == 1);
        std::memcpy(cfg.enc_key, enc_key, 32u);
        std::memcpy(cfg.ed25519_seckey, sec, 64u);
        std::memcpy(cfg.ed25519_pubkey, pub, 32u);

        shopy_ecv_pipeline_t *pipe = nullptr;
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_pipeline_create(&cfg, model_blob.data(), model_blob.size(), model_sha, &pipe));

        /* Ingest 10 seconds of H.264 frames with distinctive plaintext sentinel */
        const char kSentinel[] = "SHOPY_RAW_H264_PLAINTEXT_SENTINEL";
        std::vector<uint8_t> expected_clip;
        for (uint64_t t = 5000u; t <= 15000u; t += 1000u) {
            const bool is_idr = ((t % 2000u) == 1000u || t == 5000u);
            auto frame = make_synthetic_annexb_frame(t, is_idr, 128u);
            std::memcpy(frame.data() + 16u, kSentinel, sizeof(kSentinel));
            ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_ingest_h264_frame(pipe, frame.data(), frame.size(), t, is_idr));
            if (t >= 5000u) {
                expected_clip.insert(expected_clip.end(), frame.begin(), frame.end());
            }
        }

        /* Authorized POS sale till open + motion MUST NOT trigger anomaly */
        ASSERT_TRUE(shopy::edge_cv::TillMotionCorrelator::parse_escpos_drawer_open(0x04u));
        ASSERT_TRUE(!shopy::edge_cv::TillMotionCorrelator::parse_escpos_drawer_open(0x00u));
        ASSERT_TRUE(shopy::edge_cv::TillMotionCorrelator::detect_gpio_rising_edge(0u, 1u));
        ASSERT_TRUE(!shopy::edge_cv::TillMotionCorrelator::detect_gpio_rising_edge(1u, 1u));

        const shopy_ecv_till_event_t auth_ev{ 9001u, 14500u, true };
        ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_push_till_event(pipe, &auth_ev));

        std::vector<uint8_t> f_base(SHOPY_ECV_FRAME_WIDTH * SHOPY_ECV_FRAME_HEIGHT, 30u);
        std::vector<uint8_t> f_motion = f_base;
        for (size_t y = 30u; y < 70u; ++y) {
            for (size_t x = 40u; x < 90u; ++x) {
                f_motion[y * SHOPY_ECV_FRAME_WIDTH + x] = 230u;
            }
        }

        shopy_ecv_bbox_t boxes[SHOPY_ECV_MAX_DETECTIONS]{};
        size_t num_det = 0u;
        shopy_ecv_anomaly_result_t res{};
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f_base.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                14800u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f_motion.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                14900u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
        ASSERT_TRUE(!res.anomaly_triggered);
        ASSERT_TRUE(std::filesystem::is_empty(dir));

        /* Unauthorized till open (GPIO rising edge, no POS scan) -> triggers encrypted 10s clip */
        const shopy_ecv_till_event_t unauth_ev{ 9002u, 14950u, false };
        ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_push_till_event(pipe, &unauth_ev));
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f_base.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                15000u, boxes, SHOPY_ECV_MAX_DETECTIONS, &num_det, &res));
        ASSERT_TRUE(res.anomaly_triggered);
        ASSERT_EQ_INT(9002, res.event_id);
        ASSERT_TRUE(res.clip_frame_count == 11u);
        ASSERT_TRUE(std::filesystem::exists(res.sealed_clip_path));

        /* Verify ZERO plaintext H.264 sentinel bytes appear on disk inside .shopyenc */
        std::ifstream ifs(res.sealed_clip_path, std::ios::binary);
        std::vector<uint8_t> disk_bytes(
            (std::istreambuf_iterator<char>(ifs)),
            std::istreambuf_iterator<char>());
        ifs.close();
        ASSERT_TRUE(!disk_bytes.empty());
        const auto found = std::search(
            disk_bytes.begin(), disk_bytes.end(),
            kSentinel, kSentinel + sizeof(kSentinel) - 1u);
        ASSERT_TRUE(found == disk_bytes.end());

        /* Verify Ed25519 signature + AEAD decryption recovers exact 10s H.264 clip */
        std::vector<uint8_t> dec_clip(65536u);
        size_t dec_len = 0u;
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_verify_and_decrypt_clip(
                res.sealed_clip_path, enc_key, pub, dec_clip.data(), dec_clip.size(), &dec_len));
        ASSERT_EQ_INT(expected_clip.size(), dec_len);
        ASSERT_TRUE(std::memcmp(expected_clip.data(), dec_clip.data(), dec_len) == 0);

        /* Tampering 1 byte in disk ciphertext/envelope MUST fail Ed25519/AEAD verification */
        disk_bytes[disk_bytes.size() - 80u] ^= 0x01u;
        {
            std::ofstream ofs(res.sealed_clip_path, std::ios::binary | std::ios::trunc);
            ofs.write(reinterpret_cast<const char *>(disk_bytes.data()),
                      static_cast<std::streamsize>(disk_bytes.size()));
        }
        ASSERT_EQ_INT(
            SHOPY_ECV_ERR_CRYPTO,
            shopy_ecv_verify_and_decrypt_clip(
                res.sealed_clip_path, enc_key, pub, dec_clip.data(), dec_clip.size(), &dec_len));

        shopy_ecv_pipeline_destroy(pipe);
        shopy_crypto_memzero(enc_key, sizeof(enc_key));
        shopy_crypto_memzero(sec, sizeof(sec));
        std::filesystem::remove_all(dir);
    }
    return 0;
}

int test_odpc_rolling_purge_and_dispute_hold()
{
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_init());
    const std::filesystem::path dir = make_temp_storage_dir("purge");

    uint8_t enc_key[32], pub[32], sec[64];
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_crypto_random_bytes(enc_key, 32u));
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_ed25519_keypair_generate(pub, sec));

    const auto model_blob = shopy::edge_cv::Int8MotionDetector::serialize_model(
        make_calibrated_shelf_weights(SHOPY_ECV_CLASS_SHELF_MOTION));
    uint8_t model_sha[32];
    ASSERT_EQ_INT(SHOPY_CRYPTO_OK, shopy_sha256(model_blob.data(), model_blob.size(), model_sha));

    shopy_ecv_config_t cfg{};
    cfg.duka_id = "duka-zim-108";
    cfg.camera_id = "cam-01";
    cfg.storage_dir = dir.c_str();
    cfg.retention_days = 14u;
    cfg.till_correlation_pre_ms = 3000u;
    cfg.till_correlation_post_ms = 7000u;
    cfg.motion_threshold = 0.55f;
    cfg.ring_arena_bytes = 32768u;
    cfg.ring_max_frames = 64u;
    std::memcpy(cfg.enc_key, enc_key, 32u);
    std::memcpy(cfg.ed25519_seckey, sec, 64u);
    std::memcpy(cfg.ed25519_pubkey, pub, 32u);

    shopy_ecv_pipeline_t *pipe = nullptr;
    ASSERT_EQ_INT(
        SHOPY_ECV_OK,
        shopy_ecv_pipeline_create(&cfg, model_blob.data(), model_blob.size(), model_sha, &pipe));

    const uint64_t day_ms = 86400000ULL;
    const uint64_t t0 = 1700000000000ULL;
    std::vector<uint8_t> f0(SHOPY_ECV_FRAME_WIDTH * SHOPY_ECV_FRAME_HEIGHT, 20u);
    std::vector<uint8_t> f1 = f0;
    for (size_t y = 20u; y < 60u; ++y) {
        for (size_t x = 20u; x < 60u; ++x) {
            f1[y * SHOPY_ECV_FRAME_WIDTH + x] = 220u;
        }
    }

    auto trigger_clip = [&](uint64_t ev_id, uint64_t ts, std::string &path_out) -> int {
        shopy_ecv_bbox_t boxes[SHOPY_ECV_MAX_DETECTIONS]{};
        size_t nd = 0u;
        shopy_ecv_anomaly_result_t r{};
        /* Settle background on f0 before unauthorized till open */
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f0.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                ts - 60u, boxes, SHOPY_ECV_MAX_DETECTIONS, &nd, &r));
        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f0.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                ts - 30u, boxes, SHOPY_ECV_MAX_DETECTIONS, &nd, &r));

        const auto h264 = make_synthetic_annexb_frame(ts, true, 128u);
        ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_ingest_h264_frame(pipe, h264.data(), h264.size(), ts, true));
        const shopy_ecv_till_event_t ev{ ev_id, ts, false };
        ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_push_till_event(pipe, &ev));

        ASSERT_EQ_INT(
            SHOPY_ECV_OK,
            shopy_ecv_process_motion_frame(
                pipe, f1.data(), SHOPY_ECV_FRAME_WIDTH, SHOPY_ECV_FRAME_HEIGHT,
                ts, boxes, SHOPY_ECV_MAX_DETECTIONS, &nd, &r));
        ASSERT_TRUE(r.anomaly_triggered);
        path_out = r.sealed_clip_path;
        return 0;
    };

    std::string path_101, path_102, path_103;
    ASSERT_EQ_INT(0, trigger_clip(101u, t0, path_101));
    ASSERT_EQ_INT(0, trigger_clip(102u, t0 + 1000u, path_102));
    ASSERT_EQ_INT(0, trigger_clip(103u, t0 + 10u * day_ms, path_103));

    /* At t0 + 13 days -> 0 clips purged */
    size_t purged = 99u;
    ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_purge_expired_clips(pipe, t0 + 13u * day_ms, nullptr, 0u, &purged));
    ASSERT_EQ_INT(0, purged);

    /* At t0 + 14.1 days with event 101 pinned by active dispute -> 102 purged, 101 & 103 kept */
    const uint64_t pinned[1] = { 101u };
    ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_purge_expired_clips(pipe, t0 + 14u * day_ms + 3600000ULL, pinned, 1u, &purged));
    ASSERT_EQ_INT(1, purged);
    ASSERT_TRUE(std::filesystem::exists(path_101));
    ASSERT_TRUE(!std::filesystem::exists(path_102));
    ASSERT_TRUE(std::filesystem::exists(path_103));

    /* Once dispute closes (unpinned) -> 101 is purged immediately */
    ASSERT_EQ_INT(SHOPY_ECV_OK, shopy_ecv_purge_expired_clips(pipe, t0 + 14u * day_ms + 3600000ULL, nullptr, 0u, &purged));
    ASSERT_EQ_INT(1, purged);
    ASSERT_TRUE(!std::filesystem::exists(path_101));
    ASSERT_TRUE(std::filesystem::exists(path_103));

    shopy_ecv_pipeline_destroy(pipe);
    shopy_crypto_memzero(enc_key, sizeof(enc_key));
    shopy_crypto_memzero(sec, sizeof(sec));
    std::filesystem::remove_all(dir);
    return 0;
}

} /* namespace */

int main()
{
    RUN_TEST(test_ring_buffer_window_wrap_and_spsc);
    RUN_TEST(test_rtsp_rtp_depacketizer);
    RUN_TEST(test_int8_model_gate_and_inference);
    RUN_TEST(test_e2e_till_correlation_and_odpc_vault);
    RUN_TEST(test_odpc_rolling_purge_and_dispute_hold);

    std::printf("Summary: %d/%d tests passed.\n", g_tests_run - g_tests_failed, g_tests_run);
    return (g_tests_failed == 0) ? 0 : 1;
}
