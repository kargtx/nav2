// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay audio stream parser (RTP/TCP PCM & AAC-ELD framing for EvoAudio).
#ifndef CP_ENTRYNAV_CORE_AUDIO_STREAM_HPP
#define CP_ENTRYNAV_CORE_AUDIO_STREAM_HPP

#include <stddef.h>
#include <stdint.h>

#include <vector>

namespace cp {

enum AudioStreamKind {
    kAudioStreamMain = 0,  // Music / Siri / Calls (44.1kHz stereo)
    kAudioStreamAlt = 1    // Navigation prompts (16kHz / 44.1kHz mono/stereo, ducked over radio)
};

struct AudioFormat {
    uint32_t sampleRate;
    uint8_t channels;
    uint8_t bitsPerSample;
    uint32_t codecType;  // 0x64 = PCM, 0x100 = AAC-ELD, etc.
    AudioFormat() : sampleRate(44100), channels(2), bitsPerSample(16), codecType(0x64) {}
};

struct RtpAudioHeader {
    uint8_t payloadType;
    uint16_t seq;
    uint32_t timestamp;
    uint32_t ssrc;
    size_t headerBytes;
};

// Parses a 12-byte RTP audio header (+ optional CSRC/extension).
bool parseRtpAudioHeader(const uint8_t* pkt, size_t len, RtpAudioHeader& out);

// Reassembles length-prefixed audio packets (2-byte BE length + RTP packet) from a CarPlay audio stream,
// converting big-endian L16 PCM (RTP payload type 10/11 or 96 PCM) into native little-endian S16_LE PCM.
class CarPlayAudioStream {
public:
    typedef void (*PcmCallback)(AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t timestamp, void* user);

    explicit CarPlayAudioStream(AudioStreamKind kind = kAudioStreamMain);

    void reset();
    void setFormat(const AudioFormat& fmt) { fmt_ = fmt; }
    void setCallback(PcmCallback cb, void* user);

    // Feed TCP-framed audio bytes (u16be length prefix + RTP packet) or a single raw UDP RTP packet via feedUdp().
    bool feedTcp(const uint8_t* data, size_t len);
    bool feedUdp(const uint8_t* rtpPacket, size_t len);

    uint64_t packets() const { return packets_; }
    uint64_t droppedPackets() const { return dropped_; }

private:
    void handleRtpPayload(const RtpAudioHeader& hdr, const uint8_t* payload, size_t len);

    AudioStreamKind kind_;
    AudioFormat fmt_;
    PcmCallback cb_;
    void* user_;
    std::vector<uint8_t> tcpBuf_;
    uint16_t lastSeq_;
    bool haveSeq_;
    uint64_t packets_;
    uint64_t dropped_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_AUDIO_STREAM_HPP
