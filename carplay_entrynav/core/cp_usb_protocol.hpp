// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple USB constants and CarPlay USB Role Switch / NCM / iAP2 descriptor helpers.
#ifndef CP_ENTRYNAV_CORE_USB_PROTOCOL_HPP
#define CP_ENTRYNAV_CORE_USB_PROTOCOL_HPP

#include <stddef.h>
#include <stdint.h>

namespace cp {

const uint16_t kAppleVendorId = 0x05AC;

// Apple USB Role Switch control request (switches iPhone from USB Device to USB Host for CarPlay NCM/iAP2,
// or activates NCM + iAP2 multi-configuration on supported iOS devices).
const uint8_t kAppleRoleSwitchRequestType = 0x40;  // Vendor, Host-to-Device
const uint8_t kAppleRoleSwitchRequest = 0x51;
const uint16_t kAppleRoleSwitchValue = 0x0001;
const uint16_t kAppleRoleSwitchIndex = 0x0000;

// Apple CarPlay USB interface classes
const uint8_t kUsbClassHid = 0x03;
const uint8_t kUsbClassCdcControl = 0x02;
const uint8_t kUsbSubClassNcm = 0x0D;
const uint8_t kUsbClassCdcData = 0x0A;
const uint8_t kUsbClassVendor = 0xFF;
const uint8_t kUsbSubClassIap2 = 0xF0;
const uint8_t kUsbProtocolIap2 = 0x00;

// CarPlay default network / RTSP endpoints over USB NCM (usb0)
const uint16_t kCarPlayRtspPort = 7000;
const uint16_t kCarPlayEventPort = 7001;
const uint16_t kCarPlayTimingPort = 7002;
const uint16_t kCarPlayVideoPort = 7010;
const uint16_t kCarPlayAudioPort = 7011;
const uint16_t kCarPlayAltAudioPort = 7012;

struct UsbIap2Endpoints {
    uint8_t configuration;
    uint8_t interfaceNumber;
    uint8_t inEndpoint;
    uint8_t outEndpoint;
    bool isHid;
    bool hasNcm;
    uint8_t ncmCommIf;
    uint8_t ncmDataIf;
    uint8_t ncmDataAlt;
    uint8_t ncmInEp;
    uint8_t ncmOutEp;
    bool valid;
    UsbIap2Endpoints()
        : configuration(0),
          interfaceNumber(0),
          inEndpoint(0),
          outEndpoint(0),
          isHid(false),
          hasNcm(false),
          ncmCommIf(0),
          ncmDataIf(0),
          ncmDataAlt(0),
          ncmInEp(0),
          ncmOutEp(0),
          valid(false) {}
};

// Scans raw USB configuration descriptors for an iAP2 interface (HID or Vendor 0xFF/0xF0/0x00) and CDC NCM (0x02/0x0D).
inline bool parseAppleCarPlayDescriptors(const uint8_t* desc, size_t size, UsbIap2Endpoints& out) {
    out = UsbIap2Endpoints();
    if (!desc || size < 18 || desc[1] != 1) {
        return false;
    }
    uint8_t currentConfig = 0;
    uint8_t activeConfig = 0;
    uint8_t currentIf = 0;
    bool inIap2If = false;
    bool inNcmDataIf = false;
    bool currentIsHid = false;
    uint8_t inEp = 0;
    uint8_t outEp = 0;
    uint8_t ncmIf = 0;
    uint8_t ncmAlt = 0;
    uint8_t ncmIn = 0;
    uint8_t ncmOut = 0;

    size_t pos = desc[0];
    while (pos + 2 <= size) {
        const uint8_t len = desc[pos];
        const uint8_t type = desc[pos + 1];
        if (len < 2 || pos + len > size) {
            break;
        }
        if (type == 2 && len >= 6) {  // Configuration descriptor
            currentConfig = desc[pos + 5];
            inIap2If = false;
            inNcmDataIf = false;
        } else if (type == 4 && len >= 9) {  // Interface descriptor
            const uint8_t ifNum = desc[pos + 2];
            const uint8_t altSet = desc[pos + 3];
            const uint8_t cls = desc[pos + 5];
            const uint8_t sub = desc[pos + 6];
            const uint8_t proto = desc[pos + 7];
            inNcmDataIf = false;
            if (cls == kUsbClassCdcControl && sub == kUsbSubClassNcm) {
                out.hasNcm = true;
                out.ncmCommIf = ifNum;
            } else if (cls == kUsbClassCdcData && altSet > 0 && !out.ncmInEp) {
                inNcmDataIf = true;
                ncmIf = ifNum;
                ncmAlt = altSet;
                ncmIn = 0;
                ncmOut = 0;
            }
            const bool isVendorIap2 = (cls == kUsbClassVendor && sub == kUsbSubClassIap2 && proto == kUsbProtocolIap2);
            const bool isHid = (cls == kUsbClassHid);
            if (!out.valid && (isVendorIap2 || isHid)) {
                inIap2If = true;
                activeConfig = currentConfig;
                currentIf = ifNum;
                currentIsHid = isHid;
                inEp = 0;
                outEp = 0;
            } else {
                inIap2If = false;
            }
        } else if (type == 5 && len >= 7 && inNcmDataIf) {  // NCM Data Bulk Endpoint
            const uint8_t epAddr = desc[pos + 2];
            const uint8_t xferType = desc[pos + 3] & 0x03;
            if (xferType == 2) {
                if ((epAddr & 0x80) && !ncmIn) ncmIn = epAddr;
                if (!(epAddr & 0x80) && !ncmOut) ncmOut = epAddr;
                if (ncmIn && ncmOut) {
                    out.hasNcm = true;
                    out.ncmDataIf = ncmIf;
                    out.ncmDataAlt = ncmAlt;
                    out.ncmInEp = ncmIn;
                    out.ncmOutEp = ncmOut;
                }
            }
        } else if (type == 5 && len >= 7 && inIap2If) {  // Endpoint descriptor
            const uint8_t epAddr = desc[pos + 2];
            const uint8_t xferType = desc[pos + 3] & 0x03;
            const bool okType = currentIsHid ? (xferType == 3) : (xferType == 2);  // interrupt for HID, bulk for iAP2
            if (okType) {
                if ((epAddr & 0x80) && !inEp) {
                    inEp = epAddr;
                } else if (!(epAddr & 0x80) && !outEp) {
                    outEp = epAddr;
                }
                if (inEp && (outEp || currentIsHid)) {
                    out.configuration = activeConfig;
                    out.interfaceNumber = currentIf;
                    out.inEndpoint = inEp;
                    out.outEndpoint = outEp;
                    out.isHid = currentIsHid;
                    out.valid = true;
                }
            }
        }
        pos += len;
    }
    return out.valid || out.hasNcm;
}

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_USB_PROTOCOL_HPP
