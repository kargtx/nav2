// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay Session orchestrator: iAP2 link + MFi auth + AirPlay RTSP + Video/Audio/HID pipelines.
#ifndef CP_ENTRYNAV_CORE_SESSION_HPP
#define CP_ENTRYNAV_CORE_SESSION_HPP

#include <stdint.h>

#include <string>
#include <vector>

#include "carplay_audio_stream.hpp"
#include "carplay_hid.hpp"
#include "carplay_rtsp.hpp"
#include "carplay_video_stream.hpp"
#include "iap2_link.hpp"
#include "iap2_messages.hpp"
#include "mfi_auth.hpp"

namespace cp {

// Transport sink used by CarPlaySession to send iAP2 USB packets, RTSP/Event TCP bytes, and audio uplink.
class CarPlayTransport {
public:
    virtual ~CarPlayTransport() {}
    virtual bool sendIap2(const uint8_t* data, size_t len) = 0;
    virtual bool sendRtsp(const uint8_t* data, size_t len) = 0;
    virtual bool sendEvent(const uint8_t* data, size_t len) { return sendRtsp(data, len); }
    virtual bool sendMainAudio(const uint8_t* data, size_t len) {
        (void)data;
        (void)len;
        return false;
    }
};

struct CarPlaySessionCallbacks {
    void* user;
    void (*onCodecConfig)(const uint8_t* annexB, size_t len, void* user);
    void (*onVideoFrame)(const uint8_t* annexB, size_t len, uint64_t pts, void* user);
    void (*onAudioPcm)(AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user);
    void (*onMicRequested)(bool open, void* user);
    void (*onStateChanged)(bool active, bool streaming, void* user);
    void (*onLog)(const char* line, void* user);
    CarPlaySessionCallbacks()
        : user(nullptr),
          onCodecConfig(nullptr),
          onVideoFrame(nullptr),
          onAudioPcm(nullptr),
          onMicRequested(nullptr),
          onStateChanged(nullptr),
          onLog(nullptr) {}
};

// Orchestrates one wired CarPlay session (transport-agnostic core logic, deterministic & testable on PC).
class CarPlaySession {
public:
    CarPlaySession(const CarPlayAccessoryConfig& cfg, MfiAuthProvider& mfi, CarPlayTransport& transport,
                   const CarPlaySessionCallbacks& cbs);

    bool start();
    void stop();

    // Feed incoming bytes from each channel:
    bool feedIap2(const uint8_t* data, size_t len);
    bool feedRtsp(const uint8_t* data, size_t len);
    bool feedVideo(const uint8_t* data, size_t len);
    bool feedMainAudio(const uint8_t* data, size_t len, bool isTcpFramed = true);
    bool feedAltAudio(const uint8_t* data, size_t len, bool isTcpFramed = true);

    // Send user input & vehicle state to iPhone:
    bool sendTouch(bool down, uint8_t contactId, uint16_t x, uint16_t y);
    bool sendController(const ControllerHidState& state);
    bool setNightMode(bool night);
    bool requestSiri(bool startVoice);
    bool requestUiTakeover();
    bool sendMicPcm(const uint8_t* pcmLe, size_t len);

    bool active() const { return active_; }
    bool iap2Ready() const { return iap2Handler_.ready(); }
    bool rtspEncrypted() const { return rtsp_.isEncrypted(); }
    bool streaming() const { return rtsp_.isRecording(); }

    uint64_t videoFrames() const { return video_.framesOut(); }
    uint64_t mainAudioPackets() const { return mainAudio_.packets(); }
    uint64_t altAudioPackets() const { return altAudio_.packets(); }

private:
    static void videoCodecThunk(const uint8_t* annexB, size_t len, void* user);
    static void videoFrameThunk(const uint8_t* annexB, size_t len, uint64_t pts, void* user);
    static void audioPcmThunk(AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user);

    bool sendIap2Control(const std::vector<uint8_t>& controlMsg);
    void logLine(const char* msg);

    CarPlayAccessoryConfig cfg_;
    CarPlayTransport& transport_;
    CarPlaySessionCallbacks cbs_;
    Iap2Link iap2Link_;
    Iap2SessionHandler iap2Handler_;
    CarPlayRtspServer rtsp_;
    CarPlayVideoStream video_;
    CarPlayAudioStream mainAudio_;
    CarPlayAudioStream altAudio_;
    uint16_t micSeq_;
    uint32_t micTimestamp_;
    bool active_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_SESSION_HPP
