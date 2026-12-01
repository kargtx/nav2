// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay USB HID descriptors and report encoders for EntryNav2 touchscreen and iDrive controller.
#ifndef CP_ENTRYNAV_CORE_HID_HPP
#define CP_ENTRYNAV_CORE_HID_HPP

#include <stdint.h>

#include <vector>

namespace cp {

// HID Component IDs (matching IdentificationInformation & StartHID)
const uint16_t kHidCompTouchscreen = 1;
const uint16_t kHidCompController = 2;

// Returns USB HID Report Descriptor for single/multi-touch CarPlay display scaled to [0..maxX, 0..maxY].
std::vector<uint8_t> buildCarPlayTouchHidDescriptor(uint16_t maxX, uint16_t maxY);

// Returns USB HID Report Descriptor for EntryNav2 iDrive Controller (D-pad, Rotary dial, Select, Back, Home, Media,
// Siri, Phone).
std::vector<uint8_t> buildCarPlayControllerHidDescriptor();

// Encodes a 6-byte Touch HID input report (reportId=1, tipSwitch, contactId, x_le16, y_le16).
std::vector<uint8_t> encodeTouchHidReport(bool down, uint8_t contactId, uint16_t x, uint16_t y);

struct ControllerHidState {
    bool select;
    bool back;
    bool home;
    bool menu;
    bool dpadUp;
    bool dpadDown;
    bool dpadLeft;
    bool dpadRight;
    bool playPause;
    bool nextTrack;
    bool prevTrack;
    bool siri;
    bool phoneAccept;
    bool phoneReject;
    int8_t knobSteps;  // relative signed rotation (+ clockwise, - counter-clockwise)
    ControllerHidState()
        : select(false),
          back(false),
          home(false),
          menu(false),
          dpadUp(false),
          dpadDown(false),
          dpadLeft(false),
          dpadRight(false),
          playPause(false),
          nextTrack(false),
          prevTrack(false),
          siri(false),
          phoneAccept(false),
          phoneReject(false),
          knobSteps(0) {}
};

// Encodes a 4-byte Controller HID input report (buttons bitfield + signed rotary delta).
std::vector<uint8_t> encodeControllerHidReport(const ControllerHidState& state);

}  // namespace cp

#endif  // CP_ENTRYNAV_CORE_HID_HPP
