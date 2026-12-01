// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iAP2 Control Session message codec and handshake handler.
#include "iap2_messages.hpp"

#include <cstring>

namespace cp {

namespace {

void pushU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(v & 0xFF));
}

Iap2Param paramBytes(uint16_t id, const std::vector<uint8_t>& data) {
    Iap2Param p;
    p.id = id;
    p.data = data;
    return p;
}

Iap2Param paramString(uint16_t id, const std::string& s) {
    Iap2Param p;
    p.id = id;
    p.data.assign(s.begin(), s.end());
    p.data.push_back(0);
    return p;
}

Iap2Param paramU8(uint16_t id, uint8_t v) {
    Iap2Param p;
    p.id = id;
    p.data.push_back(v);
    return p;
}

Iap2Param paramU16(uint16_t id, uint16_t v) {
    Iap2Param p;
    p.id = id;
    pushU16(p.data, v);
    return p;
}

Iap2Param paramNone(uint16_t id) {
    Iap2Param p;
    p.id = id;
    return p;
}

void encodeParams(const std::vector<Iap2Param>& params, std::vector<uint8_t>& out) {
    for (size_t i = 0; i < params.size(); ++i) {
        const uint16_t plen = static_cast<uint16_t>(4 + params[i].data.size());
        pushU16(out, plen);
        pushU16(out, params[i].id);
        out.insert(out.end(), params[i].data.begin(), params[i].data.end());
    }
}

Iap2Param nestedGroup(uint16_t id, const std::vector<Iap2Param>& children) {
    Iap2Param p;
    p.id = id;
    encodeParams(children, p.data);
    return p;
}

}  // namespace

const Iap2Param* Iap2ControlMessage::findParam(uint16_t id) const {
    for (size_t i = 0; i < params.size(); ++i) {
        if (params[i].id == id) {
            return &params[i];
        }
    }
    return nullptr;
}

std::vector<uint8_t> encodeIap2ControlMessage(uint16_t messageId, const std::vector<Iap2Param>& params) {
    std::vector<uint8_t> body;
    encodeParams(params, body);
    const uint16_t totalLen = static_cast<uint16_t>(6 + body.size());
    std::vector<uint8_t> out;
    out.reserve(totalLen);
    out.push_back(0x40);
    out.push_back(0x40);
    pushU16(out, totalLen);
    pushU16(out, messageId);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

bool decodeIap2ControlMessage(const uint8_t* data, size_t len, Iap2ControlMessage& out) {
    out = Iap2ControlMessage();
    if (!data || len < 6 || data[0] != 0x40 || data[1] != 0x40) {
        return false;
    }
    const uint16_t totalLen = static_cast<uint16_t>((static_cast<uint16_t>(data[2]) << 8) | data[3]);
    if (totalLen < 6 || totalLen > len) {
        return false;
    }
    out.messageId = static_cast<uint16_t>((static_cast<uint16_t>(data[4]) << 8) | data[5]);
    size_t pos = 6;
    while (pos < totalLen) {
        if (pos + 4 > totalLen) {
            return false;
        }
        const uint16_t plen = static_cast<uint16_t>((static_cast<uint16_t>(data[pos]) << 8) | data[pos + 1]);
        const uint16_t pid = static_cast<uint16_t>((static_cast<uint16_t>(data[pos + 2]) << 8) | data[pos + 3]);
        if (plen < 4 || pos + plen > totalLen) {
            return false;
        }
        Iap2Param p;
        p.id = pid;
        if (plen > 4) {
            p.data.assign(data + pos + 4, data + pos + plen);
        }
        out.params.push_back(p);
        pos += plen;
    }
    return true;
}

std::vector<uint8_t> buildIap2IdentificationInfo(const Iap2AccessoryIdentity& id,
                                                 const std::vector<uint8_t>& touchHidDesc,
                                                 const std::vector<uint8_t>& knobHidDesc) {
    std::vector<Iap2Param> params;
    params.push_back(paramString(0, id.name));
    params.push_back(paramString(1, id.model));
    params.push_back(paramString(2, id.manufacturer));
    params.push_back(paramString(3, id.serial));
    params.push_back(paramString(4, id.firmwareVersion));
    params.push_back(paramString(5, id.hardwareVersion));

    // MessagesSentByAccessory (param 6): StartHID, AccessoryHIDReport, StartUSBDeviceModeAudio, StartPowerUpdates
    std::vector<uint8_t> sentMsgs;
    pushU16(sentMsgs, kIap2MsgStartHid);
    pushU16(sentMsgs, kIap2MsgAccessoryHidReport);
    pushU16(sentMsgs, kIap2MsgStartUsbDeviceModeAudio);
    pushU16(sentMsgs, kIap2MsgStartPowerUpdates);
    pushU16(sentMsgs, kIap2MsgPowerSourceUpdate);
    params.push_back(paramBytes(6, sentMsgs));

    // MessagesReceivedFromDevice (param 7): DeviceHIDReport, USBDeviceModeAudioInformation, PowerUpdate
    std::vector<uint8_t> recvMsgs;
    pushU16(recvMsgs, kIap2MsgDeviceHidReport);
    pushU16(recvMsgs, kIap2MsgUsbDeviceModeAudioInfo);
    pushU16(recvMsgs, kIap2MsgPowerUpdate);
    params.push_back(paramBytes(7, recvMsgs));

    params.push_back(paramU8(8, 2));                     // PowerProvidingCapability = Advanced
    params.push_back(paramU16(9, id.maxCurrentMa));      // MaximumCurrentDrawnFromDevice
    params.push_back(paramString(12, id.preferredLanguage));
    params.push_back(paramString(13, id.preferredLanguage));

    // USBHostTransportComponent (param 16) + CarPlay interface number (sub 3) + SupportsCarPlay (sub 4)
    {
        std::vector<Iap2Param> usbComp;
        usbComp.push_back(paramU16(0, 1));
        usbComp.push_back(paramString(1, "IAP2-USBHost"));
        usbComp.push_back(paramNone(2));  // TransportSupportsiAP2Connection
        usbComp.push_back(paramU8(3, 1));   // USBHostTransportCarPlayInterfaceNumber (NCM Control if 1)
        usbComp.push_back(paramNone(4));  // TransportSupportsCarPlay
        params.push_back(nestedGroup(16, usbComp));
    }

    // VehicleInformationComponent (param 20)
    {
        std::vector<Iap2Param> veh;
        veh.push_back(paramU16(0, 2));
        veh.push_back(paramString(1, id.name));
        veh.push_back(paramU8(2, 0));  // EngineType = Gasoline
        veh.push_back(paramString(6, id.name));
        params.push_back(nestedGroup(20, veh));
    }

    // HIDComponent for Touchscreen (param 18, component id 1)
    if (!touchHidDesc.empty()) {
        std::vector<Iap2Param> hid;
        hid.push_back(paramU16(0, 1));
        hid.push_back(paramString(1, "Touchscreen"));
        hid.push_back(paramU8(2, 4));  // Direct Touch
        params.push_back(nestedGroup(18, hid));
    }

    // HIDComponent for iDrive Controller / Buttons (param 18, component id 2)
    if (!knobHidDesc.empty()) {
        std::vector<Iap2Param> hid;
        hid.push_back(paramU16(0, 2));
        hid.push_back(paramString(1, "iDrive Controller"));
        hid.push_back(paramU8(2, 1));  // Media Playback / Navigation
        params.push_back(nestedGroup(18, hid));
    }

    return encodeIap2ControlMessage(kIap2MsgIdentInfo, params);
}

std::vector<uint8_t> buildIap2StartHid(uint16_t componentId, uint16_t vendorId, uint16_t productId,
                                       const std::vector<uint8_t>& hidReportDescriptor) {
    std::vector<Iap2Param> params;
    params.push_back(paramU16(0, componentId));
    params.push_back(paramU16(1, vendorId));
    params.push_back(paramU16(2, productId));
    params.push_back(paramBytes(4, hidReportDescriptor));
    return encodeIap2ControlMessage(kIap2MsgStartHid, params);
}

std::vector<uint8_t> buildIap2AccessoryHidReport(uint16_t componentId, const std::vector<uint8_t>& report) {
    std::vector<Iap2Param> params;
    params.push_back(paramU16(0, componentId));
    params.push_back(paramBytes(1, report));
    return encodeIap2ControlMessage(kIap2MsgAccessoryHidReport, params);
}

Iap2SessionHandler::Iap2SessionHandler(MfiAuthProvider& mfi, const Iap2AccessoryIdentity& identity,
                                       const std::vector<uint8_t>& touchHidDesc,
                                       const std::vector<uint8_t>& knobHidDesc)
    : mfi_(mfi),
      identity_(identity),
      touchHidDesc_(touchHidDesc),
      knobHidDesc_(knobHidDesc),
      authenticated_(false),
      identified_(false) {}

void Iap2SessionHandler::reset() {
    authenticated_ = false;
    identified_ = false;
    lastError_.clear();
}

bool Iap2SessionHandler::handleControlMessage(const uint8_t* data, size_t len,
                                              std::vector<std::vector<uint8_t> >& outPayloads) {
    Iap2ControlMessage msg;
    if (!decodeIap2ControlMessage(data, len, msg)) {
        lastError_ = "malformed iAP2 control message";
        return false;
    }

    switch (msg.messageId) {
        case kIap2MsgReqAuthCert: {
            std::vector<uint8_t> cert;
            std::string err;
            if (!mfi_.readCertificate(cert, err)) {
                lastError_ = "MFi readCertificate failed: " + err;
                return false;
            }
            std::vector<Iap2Param> p;
            p.push_back(paramBytes(0, cert));
            outPayloads.push_back(encodeIap2ControlMessage(kIap2MsgAuthCert, p));
            return true;
        }
        case kIap2MsgReqAuthChallenge: {
            const Iap2Param* ch = msg.findParam(0);
            if (!ch || ch->data.empty()) {
                lastError_ = "RequestAuthenticationChallengeResponse missing challenge";
                return false;
            }
            std::vector<uint8_t> sig;
            std::string err;
            if (!mfi_.signChallenge(&ch->data[0], ch->data.size(), sig, err)) {
                lastError_ = "MFi signChallenge failed: " + err;
                return false;
            }
            std::vector<Iap2Param> p;
            p.push_back(paramBytes(0, sig));
            outPayloads.push_back(encodeIap2ControlMessage(kIap2MsgAuthResponse, p));
            return true;
        }
        case kIap2MsgAuthSucceeded: {
            authenticated_ = true;
            return true;
        }
        case kIap2MsgAuthFailed: {
            authenticated_ = false;
            lastError_ = "iPhone rejected MFi authentication";
            return false;
        }
        case kIap2MsgStartIdent: {
            outPayloads.push_back(buildIap2IdentificationInfo(identity_, touchHidDesc_, knobHidDesc_));
            return true;
        }
        case kIap2MsgIdentAccepted: {
            identified_ = true;
            if (!touchHidDesc_.empty()) {
                outPayloads.push_back(buildIap2StartHid(1, 0x05AC, 0x12A8, touchHidDesc_));
            }
            if (!knobHidDesc_.empty()) {
                outPayloads.push_back(buildIap2StartHid(2, 0x05AC, 0x12A8, knobHidDesc_));
            }
            return true;
        }
        case kIap2MsgIdentRejected: {
            identified_ = false;
            lastError_ = "iPhone rejected accessory identification";
            return false;
        }
        default:
            return true;
    }
}

}  // namespace cp
