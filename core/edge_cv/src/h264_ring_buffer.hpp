/**
 * @file h264_ring_buffer.hpp
 * @brief Lock-free Single-Producer Single-Consumer (SPSC) 10-second H.264 RAM ring buffer.
 */

#ifndef SHOPY_H264_RING_BUFFER_HPP
#define SHOPY_H264_RING_BUFFER_HPP

#include "shopy_edge_cv.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace shopy::edge_cv {

struct H264FrameDesc {
    uint64_t pts_ms{0};
    uint32_t byte_offset{0};
    uint32_t byte_len{0};
    bool is_idr{false};
};

/**
 * @brief Cache-line-isolated lock-free SPSC circular frame ring with a circular byte arena.
 *
 * Zero heap allocations occur during push() or snapshot_window() (using caller-owned
 * output buffer). Evicts frames older than window_ms (10,000 ms) and overwrites old
 * payload bytes securely.
 */
class LockFreeH264RingBuffer {
public:
    LockFreeH264RingBuffer(
        size_t max_frames,
        size_t arena_bytes,
        uint64_t window_ms = SHOPY_ECV_RING_WINDOW_MS) noexcept;
    ~LockFreeH264RingBuffer();

    LockFreeH264RingBuffer(const LockFreeH264RingBuffer &) = delete;
    LockFreeH264RingBuffer &operator=(const LockFreeH264RingBuffer &) = delete;

    [[nodiscard]] bool is_valid() const noexcept;

    /**
     * @brief Producer-side lock-free push of an Annex-B H.264 Access Unit.
     *        Drops oldest frames automatically to maintain window_ms & arena capacity.
     */
    shopy_ecv_status_t push(
        const uint8_t *annexb_bytes,
        size_t byte_len,
        uint64_t pts_ms,
        bool is_idr) noexcept;

    /**
     * @brief Consumer-side snapshot of an IDR-aligned Annex-B H.264 clip inside [t_start_ms, t_end_ms].
     *        Copies directly into caller-provided RAM buffer (no disk writes).
     */
    shopy_ecv_status_t snapshot_window(
        uint64_t t_start_ms,
        uint64_t t_end_ms,
        uint8_t *out_buf,
        size_t out_cap,
        size_t &out_len,
        size_t &out_frame_count,
        uint64_t &out_actual_start_ms,
        uint64_t &out_actual_end_ms) const noexcept;

    [[nodiscard]] size_t current_frame_count() const noexcept;

private:
    size_t slot_capacity_{0};
    size_t arena_capacity_{0};
    uint64_t window_ms_{SHOPY_ECV_RING_WINDOW_MS};

    std::vector<H264FrameDesc> slots_;
    std::vector<uint8_t> arena_;

    /* Cache-line separated atomic indices (SPSC) */
    alignas(64) std::atomic<size_t> head_{0}; /* written by producer, read by consumer */
    alignas(64) std::atomic<size_t> tail_{0}; /* updated by producer on eviction, read by consumer */
    alignas(64) std::atomic<size_t> arena_write_pos_{0};
    alignas(64) std::atomic<size_t> arena_read_pos_{0};

    [[nodiscard]] size_t used_arena_bytes(size_t w, size_t r) const noexcept;
    void evict_oldest_one(size_t cur_head, size_t &cur_tail) noexcept;
};

} /* namespace shopy::edge_cv */

#endif /* SHOPY_H264_RING_BUFFER_HPP */
