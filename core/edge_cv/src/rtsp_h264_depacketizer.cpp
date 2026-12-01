/**
 * @file rtsp_h264_depacketizer.cpp
 * @brief RFC 6184 RTP H.264 depacketizer & RFC 2326 RTSP TCP interleaved header parser.
 */

#include "rtsp_h264_depacketizer.hpp"
#include "shopy_crypto_vault.h"

#include <cstring>

namespace shopy::edge_cv {

namespace {

inline constexpr uint8_t kAnnexBStart[4] = { 0x00u, 0x00u, 0x00u, 0x01u };

inline bool is_idr_or_sps(uint8_t nal_type) noexcept
{
    return nal_type == 5u || nal_type == 7u || nal_type == 8u;
}

} /* namespace */

RtpH264Depacketizer::RtpH264Depacketizer(size_t max_nal_bytes) noexcept
    : max_nal_bytes_(max_nal_bytes)
{
    fua_buf_.reserve(4096u);
}

RtpH264Depacketizer::~RtpH264Depacketizer()
{
    if (!fua_buf_.empty()) {
        shopy_crypto_memzero(fua_buf_.data(), fua_buf_.size());
    }
}

shopy_ecv_status_t RtpH264Depacketizer::parse_rtsp_interleaved_header(
    const uint8_t *tcp_bytes,
    size_t len,
    uint8_t &channel_out,
    uint16_t &payload_len_out) noexcept
{
    if (!tcp_bytes || len < 4u || tcp_bytes[0] != static_cast<uint8_t>('$')) {
        return SHOPY_ECV_ERR_PARSE;
    }
    channel_out = tcp_bytes[1];
    payload_len_out = static_cast<uint16_t>(
        (static_cast<uint16_t>(tcp_bytes[2]) << 8u) | tcp_bytes[3]);
    return SHOPY_ECV_OK;
}

shopy_ecv_status_t RtpH264Depacketizer::push_rtp_packet(
    const uint8_t *rtp_packet,
    size_t packet_len,
    uint64_t wall_ms,
    std::vector<DepacketizedNal> &out_nals) noexcept
{
    out_nals.clear();
    if (!rtp_packet || packet_len < 13u) {
        return SHOPY_ECV_ERR_PARSE;
    }

    const uint8_t version = (rtp_packet[0] >> 6u) & 0x03u;
    if (version != 2u) {
        return SHOPY_ECV_ERR_PARSE;
    }

    const bool has_padding = (rtp_packet[0] & 0x20u) != 0u;
    const bool has_ext = (rtp_packet[0] & 0x10u) != 0u;
    const size_t csrc_count = rtp_packet[0] & 0x0fu;

    size_t offset = 12u + 4u * csrc_count;
    if (offset >= packet_len) {
        return SHOPY_ECV_ERR_PARSE;
    }

    if (has_ext) {
        if (offset + 4u > packet_len) {
            return SHOPY_ECV_ERR_PARSE;
        }
        const size_t ext_words =
            (static_cast<size_t>(rtp_packet[offset + 2u]) << 8u) | rtp_packet[offset + 3u];
        offset += 4u + 4u * ext_words;
        if (offset >= packet_len) {
            return SHOPY_ECV_ERR_PARSE;
        }
    }

    size_t end = packet_len;
    if (has_padding) {
        const uint8_t pad = rtp_packet[packet_len - 1u];
        if (pad == 0u || pad > (packet_len - offset)) {
            return SHOPY_ECV_ERR_PARSE;
        }
        end -= pad;
    }

    if (offset >= end) {
        return SHOPY_ECV_ERR_PARSE;
    }

    const uint8_t *payload = rtp_packet + offset;
    const size_t plen = end - offset;
    const uint8_t nal_hdr = payload[0];
    const uint8_t nal_type = nal_hdr & 0x1fu;

    if (nal_type >= 1u && nal_type <= 23u) {
        /* Single NAL unit packet */
        if (plen + 4u > max_nal_bytes_) {
            return SHOPY_ECV_ERR_PARSE;
        }
        fua_active_ = false;
        fua_buf_.clear();

        DepacketizedNal nal;
        nal.annexb_bytes.resize(4u + plen);
        std::memcpy(nal.annexb_bytes.data(), kAnnexBStart, 4u);
        std::memcpy(nal.annexb_bytes.data() + 4u, payload, plen);
        nal.pts_ms = wall_ms;
        nal.nal_type = nal_type;
        nal.is_idr = is_idr_or_sps(nal_type);
        out_nals.push_back(std::move(nal));
        return SHOPY_ECV_OK;
    }

    if (nal_type == 24u) {
        /* STAP-A Single-Time Aggregation Packet */
        fua_active_ = false;
        fua_buf_.clear();

        size_t pos = 1u;
        while (pos < plen) {
            if (pos + 2u > plen) {
                return SHOPY_ECV_ERR_PARSE;
            }
            const size_t unit_len =
                (static_cast<size_t>(payload[pos]) << 8u) | payload[pos + 1u];
            pos += 2u;
            if (unit_len == 0u || pos + unit_len > plen || unit_len + 4u > max_nal_bytes_) {
                return SHOPY_ECV_ERR_PARSE;
            }

            const uint8_t inner_type = payload[pos] & 0x1fu;
            DepacketizedNal nal;
            nal.annexb_bytes.resize(4u + unit_len);
            std::memcpy(nal.annexb_bytes.data(), kAnnexBStart, 4u);
            std::memcpy(nal.annexb_bytes.data() + 4u, payload + pos, unit_len);
            nal.pts_ms = wall_ms;
            nal.nal_type = inner_type;
            nal.is_idr = is_idr_or_sps(inner_type);
            out_nals.push_back(std::move(nal));
            pos += unit_len;
        }
        return out_nals.empty() ? SHOPY_ECV_ERR_PARSE : SHOPY_ECV_OK;
    }

    if (nal_type == 28u) {
        /* FU-A Fragmentation Unit */
        if (plen < 2u) {
            return SHOPY_ECV_ERR_PARSE;
        }
        const uint8_t fu_indicator = payload[0];
        const uint8_t fu_header = payload[1];
        const bool start_bit = (fu_header & 0x80u) != 0u;
        const bool end_bit = (fu_header & 0x40u) != 0u;
        const uint8_t orig_type = fu_header & 0x1fu;

        if (start_bit && end_bit) {
            return SHOPY_ECV_ERR_PARSE;
        }
        if (start_bit) {
            fua_buf_.clear();
            fua_buf_.insert(fua_buf_.end(), kAnnexBStart, kAnnexBStart + 4u);
            const uint8_t reconstructed_hdr =
                static_cast<uint8_t>((fu_indicator & 0xe0u) | orig_type);
            fua_buf_.push_back(reconstructed_hdr);
            fua_nal_type_ = orig_type;
            fua_active_ = true;
        } else if (!fua_active_) {
            return SHOPY_ECV_ERR_PARSE;
        }

        const size_t frag_len = plen - 2u;
        if (fua_buf_.size() + frag_len > max_nal_bytes_) {
            fua_active_ = false;
            fua_buf_.clear();
            return SHOPY_ECV_ERR_PARSE;
        }
        fua_buf_.insert(fua_buf_.end(), payload + 2u, payload + plen);

        if (end_bit) {
            DepacketizedNal nal;
            nal.annexb_bytes = std::move(fua_buf_);
            nal.pts_ms = wall_ms;
            nal.nal_type = fua_nal_type_;
            nal.is_idr = is_idr_or_sps(fua_nal_type_);
            fua_buf_.clear();
            fua_active_ = false;
            out_nals.push_back(std::move(nal));
        }
        return SHOPY_ECV_OK;
    }

    return SHOPY_ECV_ERR_PARSE;
}

} /* namespace shopy::edge_cv */
