// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay USB HID descriptors and report encoders.
#include "carplay_hid.hpp"

namespace cp {

std::vector<uint8_t> buildCarPlayTouchHidDescriptor(uint16_t maxX, uint16_t maxY) {
    const uint8_t xLo = static_cast<uint8_t>(maxX & 0xFF);
    const uint8_t xHi = static_cast<uint8_t>((maxX >> 8) & 0xFF);
    const uint8_t yLo = static_cast<uint8_t>(maxY & 0xFF);
    const uint8_t yHi = static_cast<uint8_t>((maxY >> 8) & 0xFF);

    const uint8_t desc[] = {
        0x05, 0x0D,        // Usage Page (Digitizers)
        0x09, 0x04,        // Usage (Touch Screen)
        0xA1, 0x01,        // Collection (Application)
        0x85, 0x01,        //   Report ID (1)
        0x09, 0x22,        //   Usage (Finger)
        0xA1, 0x02,        //   Collection (Logical)
        0x09, 0x42,        //     Usage (Tip Switch)
        0x15, 0x00,        //     Logical Minimum (0)
        0x25, 0x01,        //     Logical Maximum (1)
        0x75, 0x01,        //     Report Size (1)
        0x95, 0x01,        //     Report Count (1)
        0x81, 0x02,        //     Input (Data,Var,Abs)
        0x95, 0x07,        //     Report Count (7) padding
        0x81, 0x03,        //     Input (Const)
        0x09, 0x51,        //     Usage (Contact Identifier)
        0x75, 0x08,        //     Report Size (8)
        0x95, 0x01,        //     Report Count (1)
        0x81, 0x02,        //     Input (Data,Var,Abs)
        0x05, 0x01,        //     Usage Page (Generic Desktop)
        0x09, 0x30,        //     Usage (X)
        0x15, 0x00,        //     Logical Minimum (0)
        0x26, xLo, xHi,    //     Logical Maximum (maxX)
        0x75, 0x10,        //     Report Size (16)
        0x95, 0x01,        //     Report Count (1)
        0x81, 0x02,        //     Input (Data,Var,Abs)
        0x09, 0x31,        //     Usage (Y)
        0x26, yLo, yHi,    //     Logical Maximum (maxY)
        0x81, 0x02,        //     Input (Data,Var,Abs)
        0xC0,              //   End Collection
        0xC0               // End Collection
    };
    return std::vector<uint8_t>(desc, desc + sizeof(desc));
}

std::vector<uint8_t> buildCarPlayControllerHidDescriptor() {
    static const uint8_t desc[] = {
        0x05, 0x0C,        // Usage Page (Consumer)
        0x09, 0x01,        // Usage (Consumer Control)
        0xA1, 0x01,        // Collection (Application)
        0x85, 0x02,        //   Report ID (2)
        0x15, 0x00,        //   Logical Minimum (0)
        0x25, 0x01,        //   Logical Maximum (1)
        0x75, 0x01,        //   Report Size (1)
        0x95, 0x0E,        //   Report Count (14 buttons)
        0x09, 0x41,        //   Menu Pick (Select)
        0x0A, 0x24, 0x02,  //   AC Back
        0x0A, 0x23, 0x02,  //   AC Home
        0x09, 0x40,        //   Menu
        0x09, 0x42,        //   Menu Up
        0x09, 0x43,        //   Menu Down
        0x09, 0x44,        //   Menu Left
        0x09, 0x45,        //   Menu Right
        0x09, 0xCD,        //   Play/Pause
        0x09, 0xB5,        //   Scan Next Track
        0x09, 0xB6,        //   Scan Previous Track
        0x09, 0xCF,        //   Voice Command (Siri)
        0x05, 0x0B,        //   Usage Page (Telephony)
        0x09, 0x20,        //   Hook Switch / Answer
        0x09, 0x26,        //   Drop / Reject
        0x81, 0x02,        //   Input (Data,Var,Abs)
        0x95, 0x02,        //   2 padding bits
        0x81, 0x03,        //   Input (Const)
        0x05, 0x01,        //   Usage Page (Generic Desktop)
        0x09, 0x38,        //   Usage (Wheel - rotary knob)
        0x15, 0x81,        //   Logical Minimum (-127)
        0x25, 0x7F,        //   Logical Maximum (127)
        0x75, 0x08,        //   Report Size (8)
        0x95, 0x01,        //   Report Count (1)
        0x81, 0x06,        //   Input (Data,Var,Rel)
        0xC0               // End Collection
    };
    return std::vector<uint8_t>(desc, desc + sizeof(desc));
}

std::vector<uint8_t> encodeTouchHidReport(bool down, uint8_t contactId, uint16_t x, uint16_t y) {
    std::vector<uint8_t> r(7, 0);
    r[0] = 0x01;  // Report ID
    r[1] = down ? 0x01 : 0x00;
    r[2] = contactId;
    r[3] = static_cast<uint8_t>(x & 0xFF);
    r[4] = static_cast<uint8_t>((x >> 8) & 0xFF);
    r[5] = static_cast<uint8_t>(y & 0xFF);
    r[6] = static_cast<uint8_t>((y >> 8) & 0xFF);
    return r;
}

std::vector<uint8_t> encodeControllerHidReport(const ControllerHidState& s) {
    uint16_t bits = 0;
    if (s.select) bits |= (1u << 0);
    if (s.back) bits |= (1u << 1);
    if (s.home) bits |= (1u << 2);
    if (s.menu) bits |= (1u << 3);
    if (s.dpadUp) bits |= (1u << 4);
    if (s.dpadDown) bits |= (1u << 5);
    if (s.dpadLeft) bits |= (1u << 6);
    if (s.dpadRight) bits |= (1u << 7);
    if (s.playPause) bits |= (1u << 8);
    if (s.nextTrack) bits |= (1u << 9);
    if (s.prevTrack) bits |= (1u << 10);
    if (s.siri) bits |= (1u << 11);
    if (s.phoneAccept) bits |= (1u << 12);
    if (s.phoneReject) bits |= (1u << 13);

    std::vector<uint8_t> r(4, 0);
    r[0] = 0x02;  // Report ID
    r[1] = static_cast<uint8_t>(bits & 0xFF);
    r[2] = static_cast<uint8_t>((bits >> 8) & 0xFF);
    r[3] = static_cast<uint8_t>(s.knobSteps);
    return r;
}

}  // namespace cp
