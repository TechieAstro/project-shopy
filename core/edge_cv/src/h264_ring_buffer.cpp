/**
 * @file h264_ring_buffer.cpp
 * @brief Implementation of the lock-free SPSC 10-second H.264 RAM ring buffer.
 */

#include "h264_ring_buffer.hpp"
#include "shopy_crypto_vault.h"

#include <algorithm>
#include <cstring>

namespace shopy::edge_cv {

LockFreeH264RingBuffer::LockFreeH264RingBuffer(
    size_t max_frames,
    size_t arena_bytes,
    uint64_t window_ms) noexcept
    : slot_capacity_(max_frames),
      arena_capacity_(arena_bytes),
      window_ms_(window_ms)
{
    if (max_frames >= 2u && arena_bytes >= 1024u && window_ms > 0u) {
        /* Reserve +1 sentinel slot for classic lock-free SPSC full/empty distinction */
        slots_.resize(max_frames + 1u);
        arena_.resize(arena_bytes);
    } else {
        slot_capacity_ = 0u;
        arena_capacity_ = 0u;
    }
}

LockFreeH264RingBuffer::~LockFreeH264RingBuffer()
{
    if (!arena_.empty()) {
        shopy_crypto_memzero(arena_.data(), arena_.size());
    }
    if (!slots_.empty()) {
        shopy_crypto_memzero(slots_.data(), slots_.size() * sizeof(H264FrameDesc));
    }
}

bool LockFreeH264RingBuffer::is_valid() const noexcept
{
    return slot_capacity_ >= 2u && arena_capacity_ >= 1024u &&
           !slots_.empty() && !arena_.empty();
}

size_t LockFreeH264RingBuffer::used_arena_bytes(size_t w, size_t r) const noexcept
{
    if (w >= r) {
        return w - r;
    }
    return arena_capacity_ - (r - w);
}

void LockFreeH264RingBuffer::evict_oldest_one(size_t cur_head, size_t &cur_tail) noexcept
{
    if (cur_tail == cur_head) {
        return;
    }
    const H264FrameDesc &old = slots_[cur_tail];
    const size_t new_r = (static_cast<size_t>(old.byte_offset) + old.byte_len) % arena_capacity_;
    cur_tail = (cur_tail + 1u) % slots_.size();
    tail_.store(cur_tail, std::memory_order_release);
    arena_read_pos_.store(new_r, std::memory_order_release);
}

shopy_ecv_status_t LockFreeH264RingBuffer::push(
    const uint8_t *annexb_bytes,
    size_t byte_len,
    uint64_t pts_ms,
    bool is_idr) noexcept
{
    if (!is_valid()) {
        return SHOPY_ECV_ERR_OUT_OF_MEMORY;
    }
    if (!annexb_bytes || byte_len == 0u) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }
    if (byte_len >= arena_capacity_) {
        return SHOPY_ECV_ERR_RING_FULL;
    }

    size_t cur_head = head_.load(std::memory_order_relaxed);
    size_t cur_tail = tail_.load(std::memory_order_acquire);

    /* 1. Evict frames strictly outside the 10-second rolling window */
    while (cur_tail != cur_head) {
        const uint64_t oldest_pts = slots_[cur_tail].pts_ms;
        if (pts_ms > oldest_pts && (pts_ms - oldest_pts) > window_ms_) {
            evict_oldest_one(cur_head, cur_tail);
        } else {
            break;
        }
    }

    /* 2. Evict oldest frames if descriptor ring is full */
    const size_t next_head = (cur_head + 1u) % slots_.size();
    if (next_head == cur_tail) {
        evict_oldest_one(cur_head, cur_tail);
    }

    /* 3. Evict oldest frames until circular arena has byte_len + 1 contiguous/wrapped space */
    size_t w = arena_write_pos_.load(std::memory_order_relaxed);
    size_t r = arena_read_pos_.load(std::memory_order_acquire);
    while (used_arena_bytes(w, r) + byte_len >= arena_capacity_) {
        if (cur_tail == cur_head) {
            return SHOPY_ECV_ERR_RING_FULL;
        }
        evict_oldest_one(cur_head, cur_tail);
        r = arena_read_pos_.load(std::memory_order_acquire);
    }

    /* 4. Copy frame bytes into circular arena (handling wraparound) */
    const size_t first_chunk = std::min(byte_len, arena_capacity_ - w);
    std::memcpy(arena_.data() + w, annexb_bytes, first_chunk);
    if (first_chunk < byte_len) {
        std::memcpy(arena_.data(), annexb_bytes + first_chunk, byte_len - first_chunk);
    }

    slots_[cur_head] = H264FrameDesc{
        pts_ms,
        static_cast<uint32_t>(w),
        static_cast<uint32_t>(byte_len),
        is_idr
    };

    const size_t new_w = (w + byte_len) % arena_capacity_;
    arena_write_pos_.store(new_w, std::memory_order_release);
    head_.store(next_head, std::memory_order_release);
    return SHOPY_ECV_OK;
}

shopy_ecv_status_t LockFreeH264RingBuffer::snapshot_window(
    uint64_t t_start_ms,
    uint64_t t_end_ms,
    uint8_t *out_buf,
    size_t out_cap,
    size_t &out_len,
    size_t &out_frame_count,
    uint64_t &out_actual_start_ms,
    uint64_t &out_actual_end_ms) const noexcept
{
    out_len = 0u;
    out_frame_count = 0u;
    out_actual_start_ms = 0u;
    out_actual_end_ms = 0u;

    if (!is_valid() || !out_buf || out_cap == 0u || t_end_ms < t_start_ms) {
        return SHOPY_ECV_ERR_INVALID_ARG;
    }

    const size_t snap_tail = tail_.load(std::memory_order_acquire);
    const size_t snap_head = head_.load(std::memory_order_acquire);
    if (snap_tail == snap_head) {
        return SHOPY_ECV_ERR_NO_KEYFRAME;
    }

    /* Locate first frame >= t_start_ms, backing up to the nearest preceding IDR keyframe */
    size_t start_slot = snap_head;
    size_t last_idr_before_start = snap_head;
    size_t first_idr_in_window = snap_head;

    for (size_t idx = snap_tail; idx != snap_head; idx = (idx + 1u) % slots_.size()) {
        const H264FrameDesc &d = slots_[idx];
        if (d.pts_ms < t_start_ms) {
            if (d.is_idr) {
                last_idr_before_start = idx;
            }
        } else if (d.pts_ms <= t_end_ms) {
            if (d.is_idr && first_idr_in_window == snap_head) {
                first_idr_in_window = idx;
            }
        }
    }

    if (last_idr_before_start != snap_head) {
        start_slot = last_idr_before_start;
    } else if (first_idr_in_window != snap_head) {
        start_slot = first_idr_in_window;
    } else {
        return SHOPY_ECV_ERR_NO_KEYFRAME;
    }

    size_t written = 0u;
    size_t frames = 0u;
    uint64_t first_pts = 0u;
    uint64_t last_pts = 0u;

    for (size_t idx = start_slot; idx != snap_head; idx = (idx + 1u) % slots_.size()) {
        const H264FrameDesc &d = slots_[idx];
        if (d.pts_ms > t_end_ms) {
            break;
        }
        if (written + d.byte_len > out_cap) {
            shopy_crypto_memzero(out_buf, written);
            out_len = 0u;
            return SHOPY_ECV_ERR_RING_FULL;
        }

        const size_t first_chunk = std::min(
            static_cast<size_t>(d.byte_len),
            arena_capacity_ - static_cast<size_t>(d.byte_offset));
        std::memcpy(out_buf + written, arena_.data() + d.byte_offset, first_chunk);
        if (first_chunk < d.byte_len) {
            std::memcpy(out_buf + written + first_chunk, arena_.data(), d.byte_len - first_chunk);
        }

        if (frames == 0u) {
            first_pts = d.pts_ms;
        }
        last_pts = d.pts_ms;
        written += d.byte_len;
        frames += 1u;
    }

    /* Check if producer raced and overwrote snap_tail while we copied */
    const size_t post_tail = tail_.load(std::memory_order_acquire);
    const size_t slots_len = slots_.size();
    const size_t dist_start = (start_slot + slots_len - snap_tail) % slots_len;
    const size_t dist_post = (post_tail + slots_len - snap_tail) % slots_len;
    if (dist_post > dist_start && post_tail != snap_tail) {
        shopy_crypto_memzero(out_buf, written);
        return SHOPY_ECV_ERR_RING_FULL;
    }

    out_len = written;
    out_frame_count = frames;
    out_actual_start_ms = first_pts;
    out_actual_end_ms = last_pts;
    return (frames > 0u) ? SHOPY_ECV_OK : SHOPY_ECV_ERR_NO_KEYFRAME;
}

size_t LockFreeH264RingBuffer::current_frame_count() const noexcept
{
    const size_t h = head_.load(std::memory_order_acquire);
    const size_t t = tail_.load(std::memory_order_acquire);
    return (h + slots_.size() - t) % slots_.size();
}

} /* namespace shopy::edge_cv */
