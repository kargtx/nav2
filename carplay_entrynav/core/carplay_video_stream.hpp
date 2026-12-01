// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay Mirror video stream parser: 128-byte packet header + AVCC/avcC to Annex B conversion.
#ifndef CP_ENTRYNAV_CORE_VIDEO_STREAM_HPP
#define CP_ENTRYNAV_CORE_VIDEO_STREAM_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace cp {

const size_t kCarPlayVideoHeaderSize = 128;

// CarPlay Mirror video packet payload types (header offset 4, uint16 LE)
const uint16_t kVideoPacketData = 0x0000;       // AVCC length-prefixed NAL units
const uint16_t kVideoPacketCodecCfg = 0x0001;   // avcC decoder configuration record
const uint16_t kVideoPacketHeartbeat = 0x0002;  // keepalive (empty payload)
const uint16_t kVideoPacketInit = 0x0005;       // stream parameter update

struct VideoPacketHeader {
    uint32_t payloadSize;
    uint16_t payloadType;
    uint16_t flags;
    uint64_t timestampNtp;
    uint32_t width;
    uint32_t height;
};

// Parses the 128-byte CarPlay Mirror video header. False if len < 128 or payloadSize > maxPayload.
bool parseVideoPacketHeader(const uint8_t* hdr, size_t len, VideoPacketHeader& out,
                            uint32_t maxPayload = 4u * 1024u * 1024u);

// Converts an ISO 14496-15 avcC record into Annex B SPS/PPS NAL units (00 00 00 01 ...).
bool avccConfigToAnnexB(const uint8_t* avcc, size_t len, std::vector<uint8_t>& outAnnexB,
                        uint8_t* outNaluLenSize = nullptr);

// Converts a length-prefixed AVCC access unit (typically 4-byte big-endian lengths) into Annex B.
bool avccFrameToAnnexB(const uint8_t* frame, size_t len, uint8_t naluLenSize, std::vector<uint8_t>& outAnnexB);

// Stateful stream reassembler for the TCP CarPlay Mirror video socket.
class CarPlayVideoStream {
public:
    typedef void (*CodecCallback)(const uint8_t* annexB, size_t len, void* user);
    typedef void (*FrameCallback)(const uint8_t* annexB, size_t len, uint64_t pts, void* user);

    CarPlayVideoStream();

    void reset();
    void setCallbacks(CodecCallback onCodec, FrameCallback onFrame, void* user);

    // Feeds raw bytes from the CarPlay video TCP stream; invokes callbacks for complete packets.
    bool feed(const uint8_t* data, size_t len);

    uint64_t packetsSeen() const { return packets_; }
    uint64_t framesOut() const { return frames_; }

private:
    std::vector<uint8_t> buf_;
    uint8_t naluLenSize_;
    CodecCallback onCodec_;
    FrameCallback onFrame_;
    void* user_;
    uint64_t packets_;
    uint64_t frames_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_VIDEO_STREAM_HPP
