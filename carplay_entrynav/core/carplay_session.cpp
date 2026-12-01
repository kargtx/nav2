// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay Session orchestrator.
#include "carplay_session.hpp"

#include <cstdio>
#include <cstring>

namespace cp {

namespace {

Iap2AccessoryIdentity identityFromConfig(const CarPlayAccessoryConfig& cfg) {
    Iap2AccessoryIdentity id;
    id.name = cfg.name;
    id.model = cfg.model;
    id.manufacturer = cfg.manufacturer;
    id.firmwareVersion = cfg.firmwareVersion;
    return id;
}

}  // namespace

CarPlaySession::CarPlaySession(const CarPlayAccessoryConfig& cfg, MfiAuthProvider& mfi, CarPlayTransport& transport,
                               const CarPlaySessionCallbacks& cbs)
    : cfg_(cfg),
      transport_(transport),
      cbs_(cbs),
      iap2Handler_(mfi, identityFromConfig(cfg),
                   buildCarPlayTouchHidDescriptor(static_cast<uint16_t>(cfg.display.widthPixels - 1),
                                                  static_cast<uint16_t>(cfg.display.heightPixels - 1)),
                   buildCarPlayControllerHidDescriptor()),
      rtsp_(cfg, mfi),
      mainAudio_(kAudioStreamMain),
      altAudio_(kAudioStreamAlt),
      micSeq_(1),
      micTimestamp_(0),
      active_(false) {
    video_.setCallbacks(&CarPlaySession::videoCodecThunk, &CarPlaySession::videoFrameThunk, this);
    mainAudio_.setCallback(&CarPlaySession::audioPcmThunk, this);
    altAudio_.setCallback(&CarPlaySession::audioPcmThunk, this);
}

void CarPlaySession::logLine(const char* msg) {
    if (cbs_.onLog && msg) {
        cbs_.onLog(msg, cbs_.user);
    }
}

bool CarPlaySession::start() {
    stop();
    active_ = true;
    const std::vector<uint8_t> syn = iap2Link_.startHandshake();
    if (!transport_.sendIap2(&syn[0], syn.size())) {
        active_ = false;
        return false;
    }
    logLine("iAP2 link SYN sent");
    if (cbs_.onStateChanged) {
        cbs_.onStateChanged(active_, streaming(), cbs_.user);
    }
    return true;
}

void CarPlaySession::stop() {
    const bool wasActive = active_;
    active_ = false;
    micSeq_ = 1;
    micTimestamp_ = 0;
    if (wasActive && cbs_.onMicRequested) {
        cbs_.onMicRequested(false, cbs_.user);
    }
    iap2Link_.reset();
    iap2Handler_.reset();
    rtsp_.reset();
    video_.reset();
    mainAudio_.reset();
    altAudio_.reset();
    if (wasActive && cbs_.onStateChanged) {
        cbs_.onStateChanged(false, false, cbs_.user);
    }
}

bool CarPlaySession::sendIap2Control(const std::vector<uint8_t>& controlMsg) {
    if (!active_ || iap2Link_.state() != Iap2Link::kSynchronized) {
        return false;
    }
    const std::vector<uint8_t> pkt = iap2Link_.buildDataPacket(iap2Link_.controlSessionId(), controlMsg);
    return transport_.sendIap2(&pkt[0], pkt.size());
}

bool CarPlaySession::feedIap2(const uint8_t* data, size_t len) {
    if (!active_) {
        return false;
    }
    std::vector<std::vector<uint8_t> > linkResponses;
    std::vector<std::pair<uint8_t, std::vector<uint8_t> > > payloads;
    if (!iap2Link_.feed(data, len, linkResponses, payloads)) {
        logLine("iAP2 framing error");
        return false;
    }
    for (size_t i = 0; i < linkResponses.size(); ++i) {
        if (!transport_.sendIap2(&linkResponses[i][0], linkResponses[i].size())) {
            return false;
        }
    }
    for (size_t i = 0; i < payloads.size(); ++i) {
        if (payloads[i].first == iap2Link_.controlSessionId()) {
            std::vector<std::vector<uint8_t> > replies;
            if (!iap2Handler_.handleControlMessage(&payloads[i].second[0], payloads[i].second.size(), replies)) {
                logLine(iap2Handler_.lastError().c_str());
                return false;
            }
            for (size_t r = 0; r < replies.size(); ++r) {
                if (!sendIap2Control(replies[r])) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool CarPlaySession::feedRtsp(const uint8_t* data, size_t len) {
    if (!active_) {
        return false;
    }
    const bool wasRecording = rtsp_.isRecording();
    std::vector<uint8_t> outBytes;
    RtspEvents events;
    if (!rtsp_.feed(data, len, outBytes, events)) {
        logLine("RTSP parse/decrypt failure");
        return false;
    }
    if (!outBytes.empty() && !transport_.sendRtsp(&outBytes[0], outBytes.size())) {
        return false;
    }
    if (events.micRequested && cbs_.onMicRequested) {
        cbs_.onMicRequested(true, cbs_.user);
    }
    if (events.recording != wasRecording && cbs_.onStateChanged) {
        cbs_.onStateChanged(active_, rtsp_.isRecording(), cbs_.user);
    }
    if (events.tornDown) {
        logLine("RTSP TEARDOWN received");
        if (cbs_.onMicRequested) {
            cbs_.onMicRequested(false, cbs_.user);
        }
        if (cbs_.onStateChanged) {
            cbs_.onStateChanged(active_, false, cbs_.user);
        }
    }
    return true;
}

bool CarPlaySession::feedVideo(const uint8_t* data, size_t len) {
    return active_ && video_.feed(data, len);
}

bool CarPlaySession::feedMainAudio(const uint8_t* data, size_t len, bool isTcpFramed) {
    if (!active_) return false;
    return isTcpFramed ? mainAudio_.feedTcp(data, len) : mainAudio_.feedUdp(data, len);
}

bool CarPlaySession::feedAltAudio(const uint8_t* data, size_t len, bool isTcpFramed) {
    if (!active_) return false;
    return isTcpFramed ? altAudio_.feedTcp(data, len) : altAudio_.feedUdp(data, len);
}

bool CarPlaySession::sendTouch(bool down, uint8_t contactId, uint16_t x, uint16_t y) {
    if (!active_ || !iap2Handler_.ready()) {
        return false;
    }
    const std::vector<uint8_t> report = encodeTouchHidReport(down, contactId, x, y);
    return sendIap2Control(buildIap2AccessoryHidReport(kHidCompTouchscreen, report));
}

bool CarPlaySession::sendController(const ControllerHidState& state) {
    if (!active_ || !iap2Handler_.ready()) {
        return false;
    }
    const std::vector<uint8_t> report = encodeControllerHidReport(state);
    return sendIap2Control(buildIap2AccessoryHidReport(kHidCompController, report));
}

bool CarPlaySession::setNightMode(bool night) {
    if (!active_) return false;
    PlistValue params = PlistValue::makeDict();
    params.dictVal["nightMode"] = PlistValue::makeBool(night);
    std::vector<uint8_t> bytes;
    if (!rtsp_.buildCommand("nightMode", params, bytes)) {
        return false;
    }
    return transport_.sendEvent(&bytes[0], bytes.size());
}

bool CarPlaySession::requestSiri(bool startVoice) {
    if (!active_) return false;
    PlistValue params = PlistValue::makeDict();
    params.dictVal["action"] = PlistValue::makeString(startVoice ? "buttonDown" : "buttonUp");
    std::vector<uint8_t> bytes;
    if (!rtsp_.buildCommand("siri", params, bytes)) {
        return false;
    }
    return transport_.sendEvent(&bytes[0], bytes.size());
}

bool CarPlaySession::requestUiTakeover() {
    if (!active_) return false;
    PlistValue params = PlistValue::makeDict();
    std::vector<uint8_t> bytes;
    if (!rtsp_.buildCommand("requestUI", params, bytes)) {
        return false;
    }
    return transport_.sendEvent(&bytes[0], bytes.size());
}

bool CarPlaySession::sendMicPcm(const uint8_t* pcmLe, size_t len) {
    if (!active_ || !pcmLe || !len || len > 16000) return false;
    // Frame as u16be length + 12-byte RTP header + S16_LE PCM payload
    const size_t rtpLen = 12 + len;
    std::vector<uint8_t> pkt(2 + rtpLen);
    pkt[0] = static_cast<uint8_t>((rtpLen >> 8) & 0xFF);
    pkt[1] = static_cast<uint8_t>(rtpLen & 0xFF);
    pkt[2] = 0x80;  // V=2
    pkt[3] = 96;    // Dynamic PT=96
    pkt[4] = static_cast<uint8_t>((micSeq_ >> 8) & 0xFF);
    pkt[5] = static_cast<uint8_t>(micSeq_ & 0xFF);
    ++micSeq_;
    pkt[6] = static_cast<uint8_t>((micTimestamp_ >> 24) & 0xFF);
    pkt[7] = static_cast<uint8_t>((micTimestamp_ >> 16) & 0xFF);
    pkt[8] = static_cast<uint8_t>((micTimestamp_ >> 8) & 0xFF);
    pkt[9] = static_cast<uint8_t>(micTimestamp_ & 0xFF);
    micTimestamp_ += static_cast<uint32_t>(len / 2);  // 16-bit mono samples
    pkt[10] = 0x43;                                   // SSRC "CPMC"
    pkt[11] = 0x50;
    pkt[12] = 0x4D;
    pkt[13] = 0x43;
    memcpy(&pkt[14], pcmLe, len);
    return transport_.sendMainAudio(&pkt[0], pkt.size());
}

void CarPlaySession::videoCodecThunk(const uint8_t* annexB, size_t len, void* user) {
    CarPlaySession* self = static_cast<CarPlaySession*>(user);
    if (self && self->cbs_.onCodecConfig) {
        self->cbs_.onCodecConfig(annexB, len, self->cbs_.user);
    }
}

void CarPlaySession::videoFrameThunk(const uint8_t* annexB, size_t len, uint64_t pts, void* user) {
    CarPlaySession* self = static_cast<CarPlaySession*>(user);
    if (self && self->cbs_.onVideoFrame) {
        self->cbs_.onVideoFrame(annexB, len, pts, self->cbs_.user);
    }
}

void CarPlaySession::audioPcmThunk(AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user) {
    CarPlaySession* self = static_cast<CarPlaySession*>(user);
    if (self && self->cbs_.onAudioPcm) {
        self->cbs_.onAudioPcm(kind, pcmLe, len, ts, self->cbs_.user);
    }
}

}  // namespace cp
