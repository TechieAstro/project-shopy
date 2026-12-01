/**
 * @file till_correlator.hpp
 * @brief Hardware GPIO / serial till-drawer event parser & shelf-motion correlator.
 */

#ifndef SHOPY_TILL_CORRELATOR_HPP
#define SHOPY_TILL_CORRELATOR_HPP

#include "shopy_edge_cv.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace shopy::edge_cv {

struct CorrelatedAnomaly {
    uint64_t event_id{0};
    uint64_t till_ts_ms{0};
    uint64_t motion_ts_ms{0};
};

class TillMotionCorrelator {
public:
    TillMotionCorrelator(uint32_t pre_ms, uint32_t post_ms) noexcept;

    /**
     * @brief Decode ESC/POS serial cash drawer status byte (bit 2: drawer kick pin open).
     */
    static bool parse_escpos_drawer_open(uint8_t status_byte) noexcept;

    /**
     * @brief Detect rising edge on a hardware GPIO line (0 -> 1).
     */
    static bool detect_gpio_rising_edge(uint8_t prev_level, uint8_t cur_level) noexcept;

    void push_till_event(const shopy_ecv_till_event_t &ev);

    /**
     * @brief Correlate current shelf-motion detections against buffered till events.
     *        Returns true if an unauthorized till open + shelf motion pair triggers.
     */
    bool evaluate(
        uint64_t frame_ts_ms,
        const shopy_ecv_bbox_t *detections,
        size_t num_detections,
        float threshold,
        CorrelatedAnomaly &out_anomaly);

private:
    struct TrackedTillEvent {
        shopy_ecv_till_event_t ev;
        bool triggered{false};
    };

    uint32_t pre_ms_{3000u};
    uint32_t post_ms_{7000u};
    std::deque<TrackedTillEvent> events_;
    std::vector<uint64_t> recent_motion_ts_;
};

} /* namespace shopy::edge_cv */

#endif /* SHOPY_TILL_CORRELATOR_HPP */
