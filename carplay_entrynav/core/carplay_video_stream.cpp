// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay Mirror video stream parser and AVCC -> Annex B converter.
#include "carplay_video_stream.hpp"

#include <cstring>

namespace cp {

namespace {

inline uint16_t readLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t readLe64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

inline void appendStartCode(std::vector<uint8_t>& out) {
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x01);
}

}  // namespace

bool parseVideoPacketHeader(const uint8_t* hdr, size_t len, VideoPacketHeader& out, uint32_t maxPayload) {
    if (!hdr || len < kCarPlayVideoHeaderSize) {
        return false;
    }
    out.payloadSize = readLe32(hdr + 0);
    out.payloadType = readLe16(hdr + 4);
    out.flags = readLe16(hdr + 6);
    out.timestampNtp = readLe64(hdr + 8);
    // Optional dimensions encoded at offsets 16/20 as float or u32 in AirPlay mirror init packets
    out.width = readLe32(hdr + 16);
    out.height = readLe32(hdr + 20);
    return out.payloadSize <= maxPayload;
}

bool avccConfigToAnnexB(const uint8_t* avcc, size_t len, std::vector<uint8_t>& outAnnexB, uint8_t* outNaluLenSize) {
    outAnnexB.clear();
    if (!avcc || len < 7 || avcc[0] != 1) {
        return false;
    }
    const uint8_t naluLenSize = static_cast<uint8_t>((avcc[4] & 0x03) + 1);
    if (outNaluLenSize) {
        *outNaluLenSize = naluLenSize;
    }
    size_t pos = 5;
    const uint8_t numSps = avcc[pos++] & 0x1F;
    for (uint8_t i = 0; i < numSps; ++i) {
        if (pos + 2 > len) {
            outAnnexB.clear();
            return false;
        }
        const uint16_t spsLen = static_cast<uint16_t>((static_cast<uint16_t>(avcc[pos]) << 8) | avcc[pos + 1]);
        pos += 2;
        if (pos + spsLen > len || spsLen == 0) {
            outAnnexB.clear();
            return false;
        }
        appendStartCode(outAnnexB);
        outAnnexB.insert(outAnnexB.end(), avcc + pos, avcc + pos + spsLen);
        pos += spsLen;
    }
    if (pos >= len) {
        return !outAnnexB.empty();
    }
    const uint8_t numPps = avcc[pos++];
    for (uint8_t i = 0; i < numPps; ++i) {
        if (pos + 2 > len) {
            outAnnexB.clear();
            return false;
        }
        const uint16_t ppsLen = static_cast<uint16_t>((static_cast<uint16_t>(avcc[pos]) << 8) | avcc[pos + 1]);
        pos += 2;
        if (pos + ppsLen > len || ppsLen == 0) {
            outAnnexB.clear();
            return false;
        }
        appendStartCode(outAnnexB);
        outAnnexB.insert(outAnnexB.end(), avcc + pos, avcc + pos + ppsLen);
        pos += ppsLen;
    }
    return !outAnnexB.empty();
}

bool avccFrameToAnnexB(const uint8_t* frame, size_t len, uint8_t naluLenSize, std::vector<uint8_t>& outAnnexB) {
    outAnnexB.clear();
    if (!frame || len == 0 || (naluLenSize != 1 && naluLenSize != 2 && naluLenSize != 4)) {
        return false;
    }
    size_t pos = 0;
    while (pos < len) {
        if (pos + naluLenSize > len) {
            outAnnexB.clear();
            return false;
        }
        uint32_t naluLen = 0;
        for (uint8_t i = 0; i < naluLenSize; ++i) {
            naluLen = (naluLen << 8) | frame[pos + i];
        }
        pos += naluLenSize;
        if (naluLen == 0 || pos + naluLen > len) {
            outAnnexB.clear();
            return false;
        }
        appendStartCode(outAnnexB);
        outAnnexB.insert(outAnnexB.end(), frame + pos, frame + pos + naluLen);
        pos += naluLen;
    }
    return !outAnnexB.empty();
}

CarPlayVideoStream::CarPlayVideoStream()
    : naluLenSize_(4), onCodec_(nullptr), onFrame_(nullptr), user_(nullptr), packets_(0), frames_(0) {}

void CarPlayVideoStream::reset() {
    buf_.clear();
    naluLenSize_ = 4;
    packets_ = 0;
    frames_ = 0;
}

void CarPlayVideoStream::setCallbacks(CodecCallback onCodec, FrameCallback onFrame, void* user) {
    onCodec_ = onCodec;
    onFrame_ = onFrame;
    user_ = user;
}

bool CarPlayVideoStream::feed(const uint8_t* data, size_t len) {
    if (data && len) {
        buf_.insert(buf_.end(), data, data + len);
    }
    while (buf_.size() >= kCarPlayVideoHeaderSize) {
        VideoPacketHeader hdr;
        if (!parseVideoPacketHeader(&buf_[0], buf_.size(), hdr)) {
            buf_.clear();
            return false;
        }
        const size_t total = kCarPlayVideoHeaderSize + static_cast<size_t>(hdr.payloadSize);
        if (buf_.size() < total) {
            break;
        }
        const uint8_t* payload = hdr.payloadSize ? &buf_[kCarPlayVideoHeaderSize] : nullptr;
        ++packets_;

        if (hdr.payloadType == kVideoPacketCodecCfg && payload) {
            std::vector<uint8_t> annexB;
            uint8_t nlen = 4;
            if (avccConfigToAnnexB(payload, hdr.payloadSize, annexB, &nlen)) {
                naluLenSize_ = nlen;
                if (onCodec_) {
                    onCodec_(&annexB[0], annexB.size(), user_);
                }
            }
        } else if (hdr.payloadType == kVideoPacketData && payload) {
            std::vector<uint8_t> annexB;
            if (avccFrameToAnnexB(payload, hdr.payloadSize, naluLenSize_, annexB)) {
                ++frames_;
                if (onFrame_) {
                    onFrame_(&annexB[0], annexB.size(), hdr.timestampNtp, user_);
                }
            }
        }

        buf_.erase(buf_.begin(), buf_.begin() + total);
    }
    return true;
}

}  // namespace cp
