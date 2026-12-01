/**
 * @file till_correlator.cpp
 * @brief Hardware GPIO / serial till-drawer correlation with shelf-motion detections.
 */

#include "till_correlator.hpp"

#include <algorithm>

namespace shopy::edge_cv {

TillMotionCorrelator::TillMotionCorrelator(uint32_t pre_ms, uint32_t post_ms) noexcept
    : pre_ms_(pre_ms), post_ms_(post_ms)
{
}

bool TillMotionCorrelator::parse_escpos_drawer_open(uint8_t status_byte) noexcept
{
    /* ESC/POS DLE EOT 1 / GS r 1: bit 2 (0x04) reflects DK_pin3 high when drawer open */
    return (status_byte & 0x04u) != 0u;
}

bool TillMotionCorrelator::detect_gpio_rising_edge(uint8_t prev_level, uint8_t cur_level) noexcept
{
    return (prev_level == 0u) && (cur_level != 0u);
}

void TillMotionCorrelator::push_till_event(const shopy_ecv_till_event_t &ev)
{
    /* Deduplicate identical event_id */
    for (const TrackedTillEvent &item : events_) {
        if (item.ev.event_id == ev.event_id) {
            return;
        }
    }
    events_.push_back(TrackedTillEvent{ ev, false });
    while (events_.size() > 128u) {
        events_.pop_front();
    }
}

bool TillMotionCorrelator::evaluate(
    uint64_t frame_ts_ms,
    const shopy_ecv_bbox_t *detections,
    size_t num_detections,
    float threshold,
    CorrelatedAnomaly &out_anomaly)
{
    bool has_motion = false;
    for (size_t i = 0u; i < num_detections; ++i) {
        if (detections[i].confidence >= threshold &&
            (detections[i].class_id == SHOPY_ECV_CLASS_SHELF_MOTION ||
             detections[i].class_id == SHOPY_ECV_CLASS_HAND_REACH)) {
            has_motion = true;
            break;
        }
    }

    if (has_motion) {
        recent_motion_ts_.push_back(frame_ts_ms);
        if (recent_motion_ts_.size() > 256u) {
            recent_motion_ts_.erase(recent_motion_ts_.begin());
        }
    }

    /* Prune old motion timestamps beyond pre_ms_ + post_ms_ */
    const uint64_t prune_horizon = static_cast<uint64_t>(pre_ms_) + static_cast<uint64_t>(post_ms_);
    while (!recent_motion_ts_.empty() &&
           frame_ts_ms > recent_motion_ts_.front() &&
           (frame_ts_ms - recent_motion_ts_.front()) > prune_horizon) {
        recent_motion_ts_.erase(recent_motion_ts_.begin());
    }

    for (TrackedTillEvent &tracked : events_) {
        if (tracked.triggered || tracked.ev.pos_sale_authorized) {
            continue;
        }
        const uint64_t win_start =
            (tracked.ev.timestamp_ms > pre_ms_) ? (tracked.ev.timestamp_ms - pre_ms_) : 0u;
        const uint64_t win_end = tracked.ev.timestamp_ms + post_ms_;

        for (auto it = recent_motion_ts_.rbegin(); it != recent_motion_ts_.rend(); ++it) {
            if (*it >= win_start && *it <= win_end) {
                tracked.triggered = true;
                out_anomaly.event_id = tracked.ev.event_id;
                out_anomaly.till_ts_ms = tracked.ev.timestamp_ms;
                out_anomaly.motion_ts_ms = *it;
                return true;
            }
        }
    }

    return false;
}

} /* namespace shopy::edge_cv */
