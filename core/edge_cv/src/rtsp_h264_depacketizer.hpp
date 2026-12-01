/**
 * @file rtsp_h264_depacketizer.hpp
 * @brief RFC 6184 RTP H.264 depacketizer (Single NAL, STAP-A, FU-A) & RTSP TCP parser.
 */

#ifndef SHOPY_RTSP_H264_DEPACKETIZER_HPP
#define SHOPY_RTSP_H264_DEPACKETIZER_HPP

#include "shopy_edge_cv.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shopy::edge_cv {

struct DepacketizedNal {
    std::vector<uint8_t> annexb_bytes;
    uint64_t pts_ms{0};
    uint8_t nal_type{0};
    bool is_idr{false};
};

class RtpH264Depacketizer {
public:
    explicit RtpH264Depacketizer(size_t max_nal_bytes = 256u * 1024u) noexcept;
    ~RtpH264Depacketizer();

    /**
     * @brief Parse an RFC 6184 RTP packet (starting at 12-byte RTP header).
     *        Emits zero or more complete Annex-B NAL units into out_nals.
     */
    shopy_ecv_status_t push_rtp_packet(
        const uint8_t *rtp_packet,
        size_t packet_len,
        uint64_t wall_ms,
        std::vector<DepacketizedNal> &out_nals) noexcept;

    /**
     * @brief Parse an RFC 2326 RTSP interleaved TCP frame ('$'<channel><u16_be len><payload>).
     */
    static shopy_ecv_status_t parse_rtsp_interleaved_header(
        const uint8_t *tcp_bytes,
        size_t len,
        uint8_t &channel_out,
        uint16_t &payload_len_out) noexcept;

private:
    size_t max_nal_bytes_{256u * 1024u};
    std::vector<uint8_t> fua_buf_;
    bool fua_active_{false};
    uint8_t fua_nal_type_{0};
};

} /* namespace shopy::edge_cv */

#endif /* SHOPY_RTSP_H264_DEPACKETIZER_HPP */
