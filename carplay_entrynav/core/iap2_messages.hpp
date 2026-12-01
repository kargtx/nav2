// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iAP2 Control Session messages (40 40 header, TLV parameters, Auth, Identification, HID, CarPlay Audio).
#ifndef CP_ENTRYNAV_CORE_IAP2_MESSAGES_HPP
#define CP_ENTRYNAV_CORE_IAP2_MESSAGES_HPP

#include <stdint.h>

#include <string>
#include <vector>

#include "mfi_auth.hpp"

namespace cp {

// iAP2 Control Session Message IDs
const uint16_t kIap2MsgReqAuthCert = 0xAA00;
const uint16_t kIap2MsgAuthCert = 0xAA01;
const uint16_t kIap2MsgReqAuthChallenge = 0xAA02;
const uint16_t kIap2MsgAuthResponse = 0xAA03;
const uint16_t kIap2MsgAuthFailed = 0xAA04;
const uint16_t kIap2MsgAuthSucceeded = 0xAA05;

const uint16_t kIap2MsgStartIdent = 0x1D00;
const uint16_t kIap2MsgIdentInfo = 0x1D01;
const uint16_t kIap2MsgIdentAccepted = 0x1D02;
const uint16_t kIap2MsgIdentRejected = 0x1D03;

const uint16_t kIap2MsgStartPowerUpdates = 0xAE00;
const uint16_t kIap2MsgPowerUpdate = 0xAE01;
const uint16_t kIap2MsgStopPowerUpdates = 0xAE02;
const uint16_t kIap2MsgPowerSourceUpdate = 0xAE03;

const uint16_t kIap2MsgStartHid = 0x6800;
const uint16_t kIap2MsgDeviceHidReport = 0x6801;
const uint16_t kIap2MsgAccessoryHidReport = 0x6802;
const uint16_t kIap2MsgStopHid = 0x6803;

const uint16_t kIap2MsgStartUsbDeviceModeAudio = 0xDA00;
const uint16_t kIap2MsgUsbDeviceModeAudioInfo = 0xDA01;

const uint16_t kIap2MsgStartNowPlaying = 0x5000;
const uint16_t kIap2MsgNowPlayingUpdates = 0x5001;

struct Iap2Param {
    uint16_t id;
    std::vector<uint8_t> data;
};

struct Iap2ControlMessage {
    uint16_t messageId;
    std::vector<Iap2Param> params;
    Iap2ControlMessage() : messageId(0) {}
    const Iap2Param* findParam(uint16_t id) const;
};

struct Iap2AccessoryIdentity {
    std::string name;
    std::string model;
    std::string manufacturer;
    std::string serial;
    std::string firmwareVersion;
    std::string hardwareVersion;
    std::string preferredLanguage;
    uint16_t maxCurrentMa;
    Iap2AccessoryIdentity()
        : name("BMW EntryNav2"),
          model("ENAVEVO"),
          manufacturer("BMW"),
          serial("CP-ENTRYNAV-001"),
          firmwareVersion("1.0.0"),
          hardwareVersion("DRA72x"),
          preferredLanguage("en"),
          maxCurrentMa(2100) {}
};

// Encodes and decodes iAP2 Control Session messages (magic 0x40 0x40 + u16 len + u16 msgId + params).
std::vector<uint8_t> encodeIap2ControlMessage(uint16_t messageId, const std::vector<Iap2Param>& params);
bool decodeIap2ControlMessage(const uint8_t* data, size_t len, Iap2ControlMessage& out);

// Builds IdentificationInformation (0x1D01) for wired CarPlay + HID touch/knob + USB device mode audio.
std::vector<uint8_t> buildIap2IdentificationInfo(const Iap2AccessoryIdentity& id,
                                                 const std::vector<uint8_t>& touchHidDesc,
                                                 const std::vector<uint8_t>& knobHidDesc);

// Builds StartHID (0x6800) / AccessoryHIDReport (0x6802).
std::vector<uint8_t> buildIap2StartHid(uint16_t componentId, uint16_t vendorId, uint16_t productId,
                                       const std::vector<uint8_t>& hidReportDescriptor);
std::vector<uint8_t> buildIap2AccessoryHidReport(uint16_t componentId, const std::vector<uint8_t>& report);

// Stateful iAP2 Control Session responder: drives MFi Auth -> Identification -> Power/Audio/HID ready.
class Iap2SessionHandler {
public:
    Iap2SessionHandler(MfiAuthProvider& mfi, const Iap2AccessoryIdentity& identity,
                       const std::vector<uint8_t>& touchHidDesc, const std::vector<uint8_t>& knobHidDesc);

    void reset();
    bool authenticated() const { return authenticated_; }
    bool identified() const { return identified_; }
    bool ready() const { return authenticated_ && identified_; }
    std::string lastError() const { return lastError_; }

    // Processes an incoming iAP2 Control Session payload; appends zero or more outgoing Control Session payloads.
    bool handleControlMessage(const uint8_t* data, size_t len, std::vector<std::vector<uint8_t> >& outPayloads);

private:
    MfiAuthProvider& mfi_;
    Iap2AccessoryIdentity identity_;
    std::vector<uint8_t> touchHidDesc_;
    std::vector<uint8_t> knobHidDesc_;
    bool authenticated_;
    bool identified_;
    std::string lastError_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_IAP2_MESSAGES_HPP
