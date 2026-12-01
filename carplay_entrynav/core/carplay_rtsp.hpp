// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay AirPlay RTSP / HTTP control protocol server, Pair-Verify, and encrypted transport framing.
#ifndef CP_ENTRYNAV_CORE_RTSP_HPP
#define CP_ENTRYNAV_CORE_RTSP_HPP

#include <stdint.h>

#include <map>
#include <string>
#include <vector>

#include "cp_canvas.hpp"
#include "cp_plist.hpp"
#include "mfi_auth.hpp"

namespace cp {

struct CarPlayAccessoryConfig {
    std::string deviceId;  // MAC / UUID string, e.g. "AA:BB:CC:DD:EE:FF"
    std::string name;
    std::string model;
    std::string manufacturer;
    std::string firmwareVersion;
    DisplayProfile display;
    uint16_t eventPort;
    uint16_t timingPort;
    uint16_t videoPort;
    uint16_t mainAudioPort;
    uint16_t altAudioPort;
    bool rightHandDrive;
    bool nightMode;
    CarPlayAccessoryConfig()
        : deviceId("00:11:22:33:44:55"),
          name("BMW EntryNav2"),
          model("ENAVEVO"),
          manufacturer("BMW"),
          firmwareVersion("1.0.0"),
          display(defaultDisplayProfile()),
          eventPort(7001),
          timingPort(7002),
          videoPort(7010),
          mainAudioPort(7011),
          altAudioPort(7012),
          rightHandDrive(false),
          nightMode(false) {}
};

struct RtspMessage {
    std::string method;
    std::string uri;
    std::string version;
    std::map<std::string, std::string> headers;  // lowercased header names
    std::vector<uint8_t> body;
};

struct RtspEvents {
    bool pairVerified;
    bool setupCompleted;
    bool recording;
    bool tornDown;
    bool videoRequested;
    bool mainAudioRequested;
    bool altAudioRequested;
    bool micRequested;
    bool nightModeChanged;
    bool nightModeValue;
    std::string lastCommand;
    RtspEvents()
        : pairVerified(false),
          setupCompleted(false),
          recording(false),
          tornDown(false),
          videoRequested(false),
          mainAudioRequested(false),
          altAudioRequested(false),
          micRequested(false),
          nightModeChanged(false),
          nightModeValue(false) {}
};

// Handles a 32-byte AirPlay UDP timing sync request (PT=0x52 / 0xD2) and writes the 32-byte response (PT=0x53 / 0xD3).
bool handleAirPlayTimingPacket(const uint8_t* req, size_t len, uint64_t nowNtp64, uint8_t resp[32]);

// Encodes an HTTP/RTSP response frame.
std::vector<uint8_t> formatRtspResponse(const std::string& proto, int status, const std::string& reason,
                                        const std::map<std::string, std::string>& headers,
                                        const std::vector<uint8_t>& body);

// Builds the CarPlay /info response binary plist describing screens, HID devices, audio formats, and vehicle info.
PlistValue buildCarPlayInfoPlist(const CarPlayAccessoryConfig& cfg, const std::vector<uint8_t>& touchHidDesc,
                                 const std::vector<uint8_t>& knobHidDesc);

// Stateful AirPlay/CarPlay RTSP protocol engine (transport-independent: feeds bytes, emits response bytes).
class CarPlayRtspServer {
public:
    CarPlayRtspServer(const CarPlayAccessoryConfig& cfg, MfiAuthProvider& mfi);

    void reset();

    // Feeds raw bytes from the RTSP TCP socket (handles plaintext before pair-verify, and HAP ChaCha20-Poly1305
    // encrypted chunks afterwards). Appends outgoing bytes to outBytes.
    bool feed(const uint8_t* data, size_t len, std::vector<uint8_t>& outBytes, RtspEvents& events);

    // Builds an encrypted (or plaintext) RTSP request/notification to send from head unit to iPhone (e.g. nightMode,
    // requestSiri, duckAudio, keyframeRequest).
    bool buildCommand(const std::string& commandName, const PlistValue& params, std::vector<uint8_t>& outBytes);

    bool isEncrypted() const { return encrypted_; }
    bool isRecording() const { return recording_; }

private:
    bool tryDecryptFrames();
    bool processNextPlaintextMessage(std::vector<uint8_t>& outBytes, RtspEvents& events);
    bool handleMessage(const RtspMessage& req, std::vector<uint8_t>& outPlainResponse, bool& enableEncryptionAfter,
                       RtspEvents& events);
    void encryptAndAppend(const std::vector<uint8_t>& plain, std::vector<uint8_t>& outBytes);

    bool handleInfo(const RtspMessage& req, std::vector<uint8_t>& outResp);
    bool handlePairSetup(const RtspMessage& req, std::vector<uint8_t>& outResp);
    bool handlePairVerify(const RtspMessage& req, std::vector<uint8_t>& outResp, bool& enableEncryptionAfter,
                          RtspEvents& events);
    bool handleFpSetup(const RtspMessage& req, std::vector<uint8_t>& outResp);
    bool handleSetup(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events);
    bool handleGetParameter(const RtspMessage& req, std::vector<uint8_t>& outResp);
    bool handleSetParameter(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events);
    bool handleCommand(const RtspMessage& req, std::vector<uint8_t>& outResp, RtspEvents& events);

    CarPlayAccessoryConfig cfg_;
    MfiAuthProvider& mfi_;
    std::vector<uint8_t> rxRaw_;
    std::vector<uint8_t> rxPlain_;
    bool encrypted_;
    bool recording_;
    uint8_t txKey_[32];
    uint8_t rxKey_[32];
    uint64_t txCounter_;
    uint64_t rxCounter_;
    uint8_t accSecret_[32];
    uint8_t accPublic_[32];
    uint8_t peerPublic_[32];
    uint8_t sharedSecret_[32];
    bool pairStage1Done_;
    std::string sessionId_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_RTSP_HPP
