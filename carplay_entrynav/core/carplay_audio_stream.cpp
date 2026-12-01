// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay audio stream parser.
#include "carplay_audio_stream.hpp"

#include <cstring>

namespace cp {

bool parseRtpAudioHeader(const uint8_t* pkt, size_t len, RtpAudioHeader& out) {
    if (!pkt || len < 12) {
        return false;
    }
    const uint8_t version = (pkt[0] >> 6) & 0x03;
    if (version != 2) {
        return false;
    }
    const uint8_t cc = pkt[0] & 0x0F;
    const bool hasExt = (pkt[0] & 0x10) != 0;
    size_t hdrLen = 12 + static_cast<size_t>(cc) * 4;
    if (hdrLen > len) {
        return false;
    }
    if (hasExt) {
        if (hdrLen + 4 > len) {
            return false;
        }
        const uint16_t extWords = static_cast<uint16_t>((static_cast<uint16_t>(pkt[hdrLen + 2]) << 8) | pkt[hdrLen + 3]);
        hdrLen += 4 + static_cast<size_t>(extWords) * 4;
        if (hdrLen > len) {
            return false;
        }
    }
    out.payloadType = pkt[1] & 0x7F;
    out.seq = static_cast<uint16_t>((static_cast<uint16_t>(pkt[2]) << 8) | pkt[3]);
    out.timestamp = (static_cast<uint32_t>(pkt[4]) << 24) | (static_cast<uint32_t>(pkt[5]) << 16) |
                    (static_cast<uint32_t>(pkt[6]) << 8) | static_cast<uint32_t>(pkt[7]);
    out.ssrc = (static_cast<uint32_t>(pkt[8]) << 24) | (static_cast<uint32_t>(pkt[9]) << 16) |
               (static_cast<uint32_t>(pkt[10]) << 8) | static_cast<uint32_t>(pkt[11]);
    out.headerBytes = hdrLen;
    return true;
}

CarPlayAudioStream::CarPlayAudioStream(AudioStreamKind kind)
    : kind_(kind), cb_(nullptr), user_(nullptr), lastSeq_(0), haveSeq_(false), packets_(0), dropped_(0) {}

void CarPlayAudioStream::reset() {
    tcpBuf_.clear();
    lastSeq_ = 0;
    haveSeq_ = false;
    packets_ = 0;
    dropped_ = 0;
}

void CarPlayAudioStream::setCallback(PcmCallback cb, void* user) {
    cb_ = cb;
    user_ = user;
}

bool CarPlayAudioStream::feedTcp(const uint8_t* data, size_t len) {
    if (data && len) {
        tcpBuf_.insert(tcpBuf_.end(), data, data + len);
    }
    while (tcpBuf_.size() >= 2) {
        const uint16_t pktLen = static_cast<uint16_t>((static_cast<uint16_t>(tcpBuf_[0]) << 8) | tcpBuf_[1]);
        if (pktLen < 12 || pktLen > 16384) {
            tcpBuf_.clear();
            return false;
        }
        if (tcpBuf_.size() < 2u + pktLen) {
            break;
        }
        feedUdp(&tcpBuf_[2], pktLen);
        tcpBuf_.erase(tcpBuf_.begin(), tcpBuf_.begin() + 2u + pktLen);
    }
    return true;
}

bool CarPlayAudioStream::feedUdp(const uint8_t* rtpPacket, size_t len) {
    RtpAudioHeader hdr;
    if (!parseRtpAudioHeader(rtpPacket, len, hdr)) {
        return false;
    }
    if (haveSeq_) {
        const uint16_t expected = static_cast<uint16_t>(lastSeq_ + 1);
        if (hdr.seq != expected) {
            const uint16_t gap = static_cast<uint16_t>(hdr.seq - expected);
            if (gap < 1000) {
                dropped_ += gap;
            }
        }
    }
    lastSeq_ = hdr.seq;
    haveSeq_ = true;
    ++packets_;

    const size_t payloadLen = len - hdr.headerBytes;
    if (payloadLen > 0) {
        handleRtpPayload(hdr, rtpPacket + hdr.headerBytes, payloadLen);
    }
    return true;
}

void CarPlayAudioStream::handleRtpPayload(const RtpAudioHeader& hdr, const uint8_t* payload, size_t len) {
    if (!cb_) {
        return;
    }
    // RTP payload types 10/11 are L16 big-endian; AirPlay CarPlay PCM (fmt_.codecType == 0x64) is typically LE already
    // unless BE is signalled by PT 10/11.
    if (hdr.payloadType == 10 || hdr.payloadType == 11) {
        const size_t evenLen = len & ~static_cast<size_t>(1);
        if (!evenLen) return;
        std::vector<uint8_t> le(evenLen);
        for (size_t i = 0; i < evenLen; i += 2) {
            le[i] = payload[i + 1];
            le[i + 1] = payload[i];
        }
        cb_(kind_, &le[0], le.size(), hdr.timestamp, user_);
        return;
    }
    if (fmt_.codecType == 0x64) {
        cb_(kind_, payload, len, hdr.timestamp, user_);
    }
}

}  // namespace cp
