/**
 * @file int8_motion_detector.cpp
 * @brief Quantized INT8 shelf-motion Conv2D + ReLU6 + NMS detector and ODPC biometric gate.
 */

#include "int8_motion_detector.hpp"
#include "shopy_crypto_vault.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace shopy::edge_cv {

namespace {

constexpr uint8_t kModelMagic[8] = { 'S', 'H', 'O', 'P', 'Y', 'C', 'V', '1' };
constexpr size_t kModelBlobSize = 8u + 4u + 4u + 16u + 4u + 4u + 4u + 9u + 4u + 9u + 4u; /* 70 bytes */

inline void put_u32_le(std::vector<uint8_t> &dst, uint32_t v)
{
    dst.push_back(static_cast<uint8_t>(v & 0xffu));
    dst.push_back(static_cast<uint8_t>((v >> 8u) & 0xffu));
    dst.push_back(static_cast<uint8_t>((v >> 16u) & 0xffu));
    dst.push_back(static_cast<uint8_t>((v >> 24u) & 0xffu));
}

inline uint32_t get_u32_le(const uint8_t *p) noexcept
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

inline int32_t get_i32_le(const uint8_t *p) noexcept
{
    uint32_t u = get_u32_le(p);
    int32_t v = 0;
    std::memcpy(&v, &u, sizeof(v));
    return v;
}

inline bool is_allowed_non_biometric_class(uint32_t cid) noexcept
{
    return cid == SHOPY_ECV_CLASS_SHELF_MOTION ||
           cid == SHOPY_ECV_CLASS_HAND_REACH ||
           cid == SHOPY_ECV_CLASS_TILL_ACTIVITY;
}

inline int8_t clamp_int8(int32_t v) noexcept
{
    if (v < -128) {
        return -128;
    }
    if (v > 127) {
        return 127;
    }
    return static_cast<int8_t>(v);
}

inline int8_t relu6_int8(int32_t v) noexcept
{
    if (v <= 0) {
        return 0;
    }
    if (v >= 127) {
        return 127;
    }
    return static_cast<int8_t>(v);
}

float bbox_iou(const shopy_ecv_bbox_t &a, const shopy_ecv_bbox_t &b) noexcept
{
    const float ix1 = std::max(a.x_min, b.x_min);
    const float iy1 = std::max(a.y_min, b.y_min);
    const float ix2 = std::min(a.x_max, b.x_max);
    const float iy2 = std::min(a.y_max, b.y_max);
    const float iw = std::max(0.0f, ix2 - ix1);
    const float ih = std::max(0.0f, iy2 - iy1);
    const float inter = iw * ih;
    const float area_a = std::max(0.0f, a.x_max - a.x_min) * std::max(0.0f, a.y_max - a.y_min);
    const float area_b = std::max(0.0f, b.x_max - b.x_min) * std::max(0.0f, b.y_max - b.y_min);
    const float uni = area_a + area_b - inter;
    return (uni > 1e-6f) ? (inter / uni) : 0.0f;
}

} /* namespace */

Int8MotionDetector::~Int8MotionDetector()
{
    if (!prev_luma_.empty()) {
        shopy_crypto_memzero(prev_luma_.data(), prev_luma_.size());
    }
    if (!q_diff_.empty()) {
        shopy_crypto_memzero(q_diff_.data(), q_diff_.size());
    }
    if (!q_feat_.empty()) {
        shopy_crypto_memzero(q_feat_.data(), q_feat_.size());
    }
    if (!q_score_.empty()) {
        shopy_crypto_memzero(q_score_.data(), q_score_.size());
    }
}

std::vector<uint8_t> Int8MotionDetector::serialize_model(const Int8ModelWeights &weights)
{
    std::vector<uint8_t> out;
    out.reserve(kModelBlobSize);
    out.insert(out.end(), kModelMagic, kModelMagic + 8u);
    put_u32_le(out, 1u);
    put_u32_le(out, weights.num_classes);
    for (size_t i = 0u; i < 4u; ++i) {
        put_u32_le(out, weights.class_ids[i]);
    }
    put_u32_le(out, static_cast<uint32_t>(weights.in_zero_point));
    put_u32_le(out, static_cast<uint32_t>(weights.out_scale_num));
    put_u32_le(out, weights.out_scale_shift);
    for (int8_t w : weights.conv1_kernel) {
        out.push_back(static_cast<uint8_t>(w));
    }
    put_u32_le(out, static_cast<uint32_t>(weights.conv1_bias));
    for (int8_t w : weights.conv2_kernel) {
        out.push_back(static_cast<uint8_t>(w));
    }
    put_u32_le(out, static_cast<uint32_t>(weights.conv2_bias));
    return out;
}

shopy_ecv_status_t Int8MotionDetector::load_and_verify(
    const uint8_t *model_blob,
    size_t model_len,
    const uint8_t expected_sha256[32]) noexcept
{
    if (!model_blob || model_len != kModelBlobSize || !expected_sha256) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    uint8_t actual_sha256[32];
    if (shopy_sha256(model_blob, model_len, actual_sha256) != SHOPY_CRYPTO_OK) {
        return SHOPY_ECV_ERR_CRYPTO;
    }
    if (!shopy_crypto_consttime_eq(actual_sha256, expected_sha256, 32u)) {
        return SHOPY_ECV_ERR_MODEL_UNTRUSTED;
    }

    if (std::memcmp(model_blob, kModelMagic, 8u) != 0) {
        return SHOPY_ECV_ERR_PARSE;
    }

    const uint32_t version = get_u32_le(model_blob + 8u);
    const uint32_t num_classes = get_u32_le(model_blob + 12u);
    if (version != 1u || num_classes == 0u || num_classes > 4u) {
        return SHOPY_ECV_ERR_PARSE;
    }

    Int8ModelWeights parsed{};
    parsed.num_classes = num_classes;
    for (uint32_t c = 0u; c < num_classes; ++c) {
        const uint32_t cid = get_u32_le(model_blob + 16u + c * 4u);
        if (!is_allowed_non_biometric_class(cid)) {
            return SHOPY_ECV_ERR_BIOMETRIC_BANNED;
        }
        parsed.class_ids[c] = cid;
    }

    parsed.in_zero_point = get_i32_le(model_blob + 32u);
    parsed.out_scale_num = get_i32_le(model_blob + 36u);
    parsed.out_scale_shift = get_u32_le(model_blob + 40u);
    if (parsed.out_scale_num <= 0 || parsed.out_scale_shift > 20u) {
        return SHOPY_ECV_ERR_PARSE;
    }

    for (size_t i = 0u; i < 9u; ++i) {
        parsed.conv1_kernel[i] = static_cast<int8_t>(model_blob[44u + i]);
    }
    parsed.conv1_bias = get_i32_le(model_blob + 53u);
    for (size_t i = 0u; i < 9u; ++i) {
        parsed.conv2_kernel[i] = static_cast<int8_t>(model_blob[57u + i]);
    }
    parsed.conv2_bias = get_i32_le(model_blob + 66u);

    weights_ = parsed;
    loaded_ = true;
    return SHOPY_ECV_OK;
}

shopy_ecv_status_t Int8MotionDetector::detect(
    const uint8_t *luma_frame,
    size_t width,
    size_t height,
    float confidence_threshold,
    shopy_ecv_bbox_t *detections_out,
    size_t max_detections,
    size_t &num_detections_out) noexcept
{
    num_detections_out = 0u;
    if (!loaded_ || !luma_frame || width < 16u || height < 16u ||
        (max_detections > 0u && !detections_out)) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    const size_t pixels = width * height;
    if (prev_w_ != width || prev_h_ != height) {
        prev_luma_.assign(luma_frame, luma_frame + pixels);
        prev_w_ = width;
        prev_h_ = height;
        q_diff_.resize(pixels);
        q_feat_.resize((width / 2u) * (height / 2u));
        q_score_.resize((width / 4u) * (height / 4u));
        return SHOPY_ECV_OK;
    }

    /* Step 1: Temporal delta -> quantized INT8 input tensor [0..127] */
    for (size_t i = 0u; i < pixels; ++i) {
        const int32_t d = std::abs(
            static_cast<int32_t>(luma_frame[i]) - static_cast<int32_t>(prev_luma_[i]));
        q_diff_[i] = clamp_int8((d >> 1) - weights_.in_zero_point);
        prev_luma_[i] = luma_frame[i];
    }

    /* Step 2: Stride-2 3x3 INT8 Conv2D + ReLU6 */
    const size_t w1 = width / 2u;
    const size_t h1 = height / 2u;
    for (size_t y = 0u; y < h1; ++y) {
        for (size_t x = 0u; x < w1; ++x) {
            const size_t sy = y * 2u;
            const size_t sx = x * 2u;
            int32_t acc = weights_.conv1_bias;
            for (int ky = -1; ky <= 1; ++ky) {
                const size_t iy = std::clamp<ptrdiff_t>(
                    static_cast<ptrdiff_t>(sy) + ky, 0, static_cast<ptrdiff_t>(height) - 1);
                for (int kx = -1; kx <= 1; ++kx) {
                    const size_t ix = std::clamp<ptrdiff_t>(
                        static_cast<ptrdiff_t>(sx) + kx, 0, static_cast<ptrdiff_t>(width) - 1);
                    const int32_t v = q_diff_[iy * width + ix];
                    const int32_t w = weights_.conv1_kernel[static_cast<size_t>((ky + 1) * 3 + (kx + 1))];
                    acc += v * w;
                }
            }
            const int32_t req = (acc * weights_.out_scale_num) >> weights_.out_scale_shift;
            q_feat_[y * w1 + x] = relu6_int8(req);
        }
    }

    /* Step 3: Stride-2 3x3 INT8 Conv2D head -> spatial activation grid */
    const size_t w2 = w1 / 2u;
    const size_t h2 = h1 / 2u;
    std::vector<shopy_ecv_bbox_t> candidates;
    for (size_t y = 0u; y < h2; ++y) {
        for (size_t x = 0u; x < w2; ++x) {
            const size_t sy = y * 2u;
            const size_t sx = x * 2u;
            int32_t acc = weights_.conv2_bias;
            for (int ky = -1; ky <= 1; ++ky) {
                const size_t iy = std::clamp<ptrdiff_t>(
                    static_cast<ptrdiff_t>(sy) + ky, 0, static_cast<ptrdiff_t>(h1) - 1);
                for (int kx = -1; kx <= 1; ++kx) {
                    const size_t ix = std::clamp<ptrdiff_t>(
                        static_cast<ptrdiff_t>(sx) + kx, 0, static_cast<ptrdiff_t>(w1) - 1);
                    const int32_t v = q_feat_[iy * w1 + ix];
                    const int32_t w = weights_.conv2_kernel[static_cast<size_t>((ky + 1) * 3 + (kx + 1))];
                    acc += v * w;
                }
            }
            const int32_t req = (acc * weights_.out_scale_num) >> weights_.out_scale_shift;
            const int8_t score_q = relu6_int8(req);
            q_score_[y * w2 + x] = score_q;

            const float conf = static_cast<float>(score_q) / 127.0f;
            if (conf >= confidence_threshold) {
                const float cell_w = 1.0f / static_cast<float>(w2);
                const float cell_h = 1.0f / static_cast<float>(h2);
                shopy_ecv_bbox_t box{};
                box.x_min = std::max(0.0f, (static_cast<float>(x) - 0.5f) * cell_w);
                box.y_min = std::max(0.0f, (static_cast<float>(y) - 0.5f) * cell_h);
                box.x_max = std::min(1.0f, (static_cast<float>(x) + 1.5f) * cell_w);
                box.y_max = std::min(1.0f, (static_cast<float>(y) + 1.5f) * cell_h);
                box.confidence = conf;
                box.class_id = weights_.class_ids[0];
                candidates.push_back(box);
            }
        }
    }

    /* Step 4: Greedy Non-Maximum Suppression (IoU > 0.35) */
    std::sort(candidates.begin(), candidates.end(),
        [](const shopy_ecv_bbox_t &a, const shopy_ecv_bbox_t &b) {
            return a.confidence > b.confidence;
        });

    for (const shopy_ecv_bbox_t &cand : candidates) {
        if (num_detections_out >= max_detections) {
            break;
        }
        bool suppressed = false;
        for (size_t j = 0u; j < num_detections_out; ++j) {
            if (bbox_iou(cand, detections_out[j]) > 0.35f) {
                suppressed = true;
                break;
            }
        }
        if (!suppressed) {
            detections_out[num_detections_out++] = cand;
        }
    }

    return SHOPY_ECV_OK;
}

} /* namespace shopy::edge_cv */
