/**
 * @file int8_motion_detector.hpp
 * @brief Quantized INT8 shelf-motion detector with strict ODPC zero-biometric gate.
 */

#ifndef SHOPY_INT8_MOTION_DETECTOR_HPP
#define SHOPY_INT8_MOTION_DETECTOR_HPP

#include "shopy_edge_cv.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace shopy::edge_cv {

struct Int8ModelWeights {
    std::array<uint32_t, 4> class_ids{
        SHOPY_ECV_CLASS_SHELF_MOTION, 0u, 0u, 0u
    };
    uint32_t num_classes{1u};
    int32_t in_zero_point{0};
    int32_t out_scale_num{1};
    uint32_t out_scale_shift{7u};
    std::array<int8_t, 9> conv1_kernel{};
    int32_t conv1_bias{0};
    std::array<int8_t, 9> conv2_kernel{};
    int32_t conv2_bias{0};
};

class Int8MotionDetector {
public:
    Int8MotionDetector() noexcept = default;
    ~Int8MotionDetector();

    /**
     * @brief Verify SHA-256 allowlist, reject any biometric classes, and load INT8 weights.
     */
    shopy_ecv_status_t load_and_verify(
        const uint8_t *model_blob,
        size_t model_len,
        const uint8_t expected_sha256[32]) noexcept;

    /**
     * @brief Run quantized INT8 temporal-motion Conv2D + ReLU6 + NMS on luma frame.
     */
    shopy_ecv_status_t detect(
        const uint8_t *luma_frame,
        size_t width,
        size_t height,
        float confidence_threshold,
        shopy_ecv_bbox_t *detections_out,
        size_t max_detections,
        size_t &num_detections_out) noexcept;

    /**
     * @brief Serialize an Int8ModelWeights descriptor into a canonical SHOPYCV1 binary blob.
     */
    static std::vector<uint8_t> serialize_model(const Int8ModelWeights &weights);

private:
    bool loaded_{false};
    Int8ModelWeights weights_{};
    std::vector<uint8_t> prev_luma_;
    size_t prev_w_{0};
    size_t prev_h_{0};
    std::vector<int8_t> q_diff_;
    std::vector<int8_t> q_feat_;
    std::vector<int8_t> q_score_;
};

} /* namespace shopy::edge_cv */

#endif /* SHOPY_INT8_MOTION_DETECTOR_HPP */
