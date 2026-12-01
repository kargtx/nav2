// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The iDrive controller's status messages (MOST FBlock 0xE5) as CarPlay key and rotary events, two protocols.
#ifndef CP_ENTRYNAV_PLATFORM_EVO_CCS_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_CCS_HPP

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "cp_input.hpp"

namespace cp {

struct CcsEvent {
    int kind;  // 1 a key (keycode, down), 2 relative steps (keycode, delta)
    uint32_t keycode;
    int down;
    int delta;
    const char* what;
};

class CcsDecoder {
public:
    enum { kInstance = 0x03, kCcsInstance = 0x01 };
    enum { kSlots = 7 };

    CcsDecoder() : position_(-1), tilt_(0), push_(false), ccsPosition_(-1), ccsTilt_(0), ccsPush_(false) {
        static const uint32_t kDefaultKeys[kSlots] = {CPK_HOME,       CPK_BACK,      0, CPK_CALL, CPK_MEDIA,
                                                      CPK_NAVIGATION, CPK_NAVIGATION};
        for (int i = 0; i < kSlots; ++i) {
            slotKeys_[i] = kDefaultKeys[i];
            slots_[i] = ccsSlots_[i] = false;
        }
    }

    void setSlotKey(int slot, uint32_t key) {
        if (slot >= 0 && slot < kSlots) {
            slotKeys_[slot] = key;
        }
    }
    uint32_t slotKey(int slot) const { return slot >= 0 && slot < kSlots ? slotKeys_[slot] : 0; }
    static const char* slotName(int slot) {
        static const char* const kNames[kSlots] = {"MENU", "BACK", "OPTIONS", "COM", "MEDIA", "NAV", "MAP"};
        return slot >= 0 && slot < kSlots ? kNames[slot] : "?";
    }
    static int slotByName(const char* name) {
        for (int i = 0; name && i < kSlots; ++i) {
            if (!strcmp(name, slotName(i))) {
                return i;
            }
        }
        return -1;
    }

    int feed(uint8_t fblock, uint8_t inst, uint16_t fkt, uint8_t op, const uint8_t* d, size_t n, CcsEvent* out,
             int max) {
        Events events(out, max);
        if (fblock != 0xE5 || op != 0xC || !d) {
            return 0;
        }
        if ((fkt == 0xC10 || fkt == 0xC20) && inst == kCcsInstance) {
            return fkt == 0xC10 ? ccsRotary(d, n, events) : ccsButton(d, n, events);
        }
        if (inst != kInstance) {
            return 0;
        }
        if (fkt == 0xC46 && n >= 5) {
            const int position = (d[1] << 8) | d[2];
            if (position_ >= 0 && position != position_) {
                rotate(steps(position, position_), events);
            }
            position_ = position;
            setTilt(clockTilt(d[4]), tilt_, events);
            const bool push = d[3] != 0;
            if (push != push_) {
                events.add(1, CPK_DPAD_CENTER, push, 0, "PUSH");
                push_ = push;
            }
        } else if ((fkt == 0xC47 || fkt == 0xC4F) && n >= 1) {
            for (int slot = 0; slot < kSlots && static_cast<size_t>(slot) < n; ++slot) {
                setSlot(slot, d[slot] != 0, slots_, events);
            }
        }
        return events.count;
    }

private:
    struct Events {
        CcsEvent* out;
        int max;
        int count;
        Events(CcsEvent* to, int room) : out(to), max(room), count(0) {}
        void add(int kind, uint32_t keycode, int down, int delta, const char* what) {
            if (out && count < max) {
                const CcsEvent event = {kind, keycode, down, delta, what};
                out[count++] = event;
            }
        }
    };

    static int steps(int now, int before) { return static_cast<int16_t>(static_cast<uint16_t>(now - before)); }
    static void rotate(int delta, Events& events) {
        if (delta != 0) {
            events.add(2, CPK_ROTARY_CONTROLLER, 0, delta, "ROTARY");
        }
    }
    static uint32_t clockTilt(unsigned hour) {
        if (hour == 0 || hour > 12) return 0;
        return hour == 12 || hour <= 2 ? CPK_DPAD_UP
               : hour <= 5             ? CPK_DPAD_RIGHT
               : hour <= 8             ? CPK_DPAD_DOWN
                                       : CPK_DPAD_LEFT;
    }
    static uint32_t bitTilt(unsigned bits) {
        switch (bits) {
            case 1: return CPK_DPAD_UP;
            case 2: return CPK_DPAD_RIGHT;
            case 4: return CPK_DPAD_DOWN;
            case 8: return CPK_DPAD_LEFT;
            default: return 0;
        }
    }
    static const char* tiltName(uint32_t key) {
        switch (key) {
            case CPK_DPAD_UP: return "TILT_UP";
            case CPK_DPAD_DOWN: return "TILT_DOWN";
            case CPK_DPAD_LEFT: return "TILT_LEFT";
            case CPK_DPAD_RIGHT: return "TILT_RIGHT";
            default: return "TILT_?";
        }
    }
    static void setTilt(uint32_t key, uint32_t& held, Events& events) {
        if (key == held) return;
        if (held) events.add(1, held, 0, 0, tiltName(held));
        if (key) events.add(1, key, 1, 0, tiltName(key));
        held = key;
    }
    void setSlot(int slot, bool down, bool* state, Events& events) {
        if (down != state[slot]) {
            state[slot] = down;
            events.add(1, slotKeys_[slot], down ? 1 : 0, 0, slotName(slot));
        }
    }
    int ccsRotary(const uint8_t* d, size_t n, Events& events) {
        if (n < 7) return 0;
        const int position = (d[3] << 8) | d[4];
        if (d[2] == 0xFF || d[5] != 0x1E) {
            ccsPosition_ = -1;
            return 0;
        }
        if (d[6] != 0 || ccsPosition_ < 0) {
            ccsPosition_ = position;
            return 0;
        }
        const int delta = steps(position, ccsPosition_);
        ccsPosition_ = position;
        rotate(delta, events);
        return events.count;
    }
    int ccsButton(const uint8_t* d, size_t n, Events& events) {
        if (n < 7 || d[2] == 0xFF || d[3] > 2) return 0;
        const bool down = d[3] != 0;
        const uint8_t cluster = d[5], sensor = d[6];
        if (cluster == 0x1E) {
            if (sensor == 1 && down != ccsPush_) {
                ccsPush_ = down;
                events.add(1, CPK_DPAD_CENTER, down ? 1 : 0, 0, "PUSH");
            }
        } else if (cluster == 0x1D) {
            setTilt(down && d[4] ? bitTilt(d[4]) : 0, ccsTilt_, events);
        } else if (cluster == 0x00) {
            for (int slot = 0; slot < kSlots; ++slot) {
                if (sensor == (1u << slot)) setSlot(slot, down, ccsSlots_, events);
            }
        }
        return events.count;
    }

    int position_;
    uint32_t tilt_;
    bool push_;
    bool slots_[kSlots];
    bool ccsSlots_[kSlots];
    uint32_t slotKeys_[kSlots];
    int ccsPosition_;
    uint32_t ccsTilt_;
    bool ccsPush_;
};

class CcsProtocol {
public:
    enum Kind { kUnknown, kCcs35up, kOlder };
    enum { kSilenceMs = 2000 };
    CcsProtocol() : kind_(kUnknown), asked_(false), olderAsked_(false), askedMs_(0) {}
    Kind kind() const { return kind_; }
    static const char* name(Kind kind) {
        return kind == kCcs35up ? "CCS35up (E5.03)" : kind == kOlder ? "older CCS (E5.01, C10/C20)" : "unknown";
    }
    static Kind of(uint8_t inst, uint16_t fkt) {
        if (inst == CcsDecoder::kInstance && (fkt == 0xC46 || fkt == 0xC47 || fkt == 0xC4F)) return kCcs35up;
        if (inst == CcsDecoder::kCcsInstance && (fkt == 0xC10 || fkt == 0xC20)) return kOlder;
        return kUnknown;
    }
    void ccs35upAsked(uint32_t nowMs) {
        asked_ = true;
        askedMs_ = nowMs;
    }
    bool olderDue(uint32_t nowMs) {
        if (!asked_ || olderAsked_ || kind_ != kUnknown || nowMs - askedMs_ < static_cast<uint32_t>(kSilenceMs))
            return false;
        olderAsked_ = true;
        return true;
    }
    bool accept(uint8_t inst, uint16_t fkt) {
        const Kind kind = of(inst, fkt);
        if (kind == kUnknown) return true;
        if (kind_ == kUnknown) kind_ = kind;
        return kind == kind_;
    }

private:
    Kind kind_;
    bool asked_, olderAsked_;
    uint32_t askedMs_;
};

}  // namespace cp

#endif  // CP_ENTRYNAV_PLATFORM_EVO_CCS_HPP
