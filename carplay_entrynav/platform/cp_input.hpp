// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// CarPlay input event structures (touchscreen contacts and iDrive controller keycodes).
#ifndef CP_ENTRYNAV_PLATFORM_CP_INPUT_HPP
#define CP_ENTRYNAV_PLATFORM_CP_INPUT_HPP

#include <stdint.h>

namespace cp {

const int kTouchMaxContacts = 8;

struct TouchPointOut {
    int id;
    int x;
    int y;
};

struct TouchEventOut {
    int action;  // 0=DOWN, 1=UP, 2=MOVE, 5=POINTER_DOWN, 6=POINTER_UP
    int index;
    int n;
    TouchPointOut p[kTouchMaxContacts];
};

// Internal controller keycodes mapped to CarPlay HID reports in ServiceApp.
enum KeyCode {
    CPK_NONE = 0,
    CPK_HOME = 3,
    CPK_BACK = 4,
    CPK_CALL = 5,
    CPK_DPAD_UP = 19,
    CPK_DPAD_DOWN = 20,
    CPK_DPAD_LEFT = 21,
    CPK_DPAD_RIGHT = 22,
    CPK_DPAD_CENTER = 23,
    CPK_VOICE = 84,
    CPK_MEDIA_PLAY_PAUSE = 85,
    CPK_MEDIA_NEXT = 87,
    CPK_MEDIA_PREVIOUS = 88,
    CPK_MEDIA = 65537,
    CPK_NAVIGATION = 65538,
    CPK_TEL = 65540,
    CPK_ROTARY_CONTROLLER = 65536
};

}  // namespace cp

#endif  // CP_ENTRYNAV_PLATFORM_CP_INPUT_HPP
