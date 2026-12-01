// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive controller, steering wheel buttons, and volume (vMOST) mapped to CarPlay HID events.
#ifndef CP_ENTRYNAV_PLATFORM_EVO_KNOB_HPP
#define CP_ENTRYNAV_PLATFORM_EVO_KNOB_HPP

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <atomic>

#include "carplay_hid.hpp"
#include "evo_ccs.hpp"
#include "input_mode.hpp"
#include "vmost_client.hpp"
#include "wheel_roller.hpp"

namespace evo {

void configureHardKeys(cp::CcsDecoder& d);
bool isAppKey(uint32_t keycode);
bool isBackKey(uint32_t keycode);

// Converts one decoded iDrive CcsEvent into a CarPlay ControllerHidState report.
bool ccsEventToHidState(const cp::CcsEvent& ev, cp::ControllerHidState& out);

void normalizePushButtons(const uint8_t* in, size_t n, uint8_t* prev, uint8_t* out);

const uint8_t kCcsFallbackInstance = cp::CcsDecoder::kCcsInstance;
const uint16_t kCcsFallbackFunctions[] = {0xC10, 0xC20};
const uint8_t kCcsFallbackShadows[] = {0x02, 0x10, 0x12, 0x14};

const uint16_t kMflTelephoneFkt = 0x400;
const uint16_t kMflVoiceFkt = 0x512;
const uint32_t kVoiceHoldMs = 800;
int decodeTelephoneButton(const VmostMsgView& m);
int decodeVoiceButton(const VmostMsgView& m);
int decodeRotarySteps(const VmostMsgView& m);
int decodeRotaryPress(const VmostMsgView& m);

const uint8_t kVolumeFblock = 0x15, kVolumeCsInstance = 0x0C, kVolumeMflInstance = 0x02;
const uint16_t kVolumeCsFkt = 0xC01, kVolumeMflFkt = 0x401;
int decodeVolumeButton(const VmostMsgView& m, unsigned* steps);

const uint8_t kAudioMasterFblock = 0x20, kAudioMasterInstance = 0x00;
const uint16_t kVolumeLevelFkt = 0xC08;
const uint8_t kWholeVolumeArray = 0x00, kEntertainmentVolume = 0x01;
inline bool isEntertainmentVolume(uint8_t posX) {
    return posX == kWholeVolumeArray || posX == kEntertainmentVolume;
}
struct VolumeLevel {
    unsigned value, min, max;
};
bool decodeVolumeLevel(const VmostMsgView& m, VolumeLevel& out);

class EvoKnob {
public:
    typedef void (*Callback)(const cp::CcsEvent&, void*);
    typedef void (*VolumeCallback)(unsigned int, void*);
    typedef void (*HardKeyCallback)(const char*, void*);
    typedef void (*VolumeLevelCallback)(const VolumeLevel&, void*);
    typedef void (*WheelSkipCallback)(int direction, void*);

    EvoKnob();
    ~EvoKnob();

    bool start(InputMode mode, Callback cb, void* user);
    void setOwned(bool owned);
    void setVolumeCallback(VolumeCallback cb, void* user) { volCb_ = cb; volUser_ = user; }
    void setHardKeyCallback(HardKeyCallback cb, void* user) { keyCb_ = cb; keyUser_ = user; }
    void setAppKeyCallback(HardKeyCallback cb, void* user) { appKeyCb_ = cb; appKeyUser_ = user; }
    void setAsideKeyCallback(HardKeyCallback cb, void* user) { asideKeyCb_ = cb; asideKeyUser_ = user; }
    void setVolumeLevelCallback(VolumeLevelCallback cb, void* user) { levelCb_ = cb; levelUser_ = user; }
    void setWheelSkipCallback(WheelSkipCallback cb, void* user) { wheelCb_ = cb; wheelUser_ = user; }
    void setPhoneToIdrive(bool v) { phoneToIdrive_ = v; }
    void setWheelRepeat(bool v) { wheelRepeat_ = v; }
    void stop();
    void summary() const;
    void onMessage(const VmostMsgView& m);
    void onTick(uint32_t nowMs);

private:
    static void* threadMain(void* self);
    void run();
    bool load();
    void forwardKey(uint32_t keycode, const char* what);
    bool takeHeld(uint32_t keycode);
    void releaseHeldKeys(const char* why);

    InputMode mode_;
    Callback cb_;
    void* user_;
    pthread_t thread_;
    bool started_;
    std::atomic<bool> running_, owned_;
    VmostClient vmost_;
    bool connected_;
    unsigned gets_;
    uint8_t registered_[8];
    int nRegistered_;
    uint8_t volRegistered_[2];
    int nVolRegistered_;
    VolumeCallback volCb_;
    VolumeLevelCallback levelCb_;
    void* levelUser_;
    bool levelRegistered_;
    unsigned levels_;
    HardKeyCallback keyCb_;
    void* keyUser_, *volUser_;
    HardKeyCallback appKeyCb_;
    void* appKeyUser_;
    HardKeyCallback asideKeyCb_;
    void* asideKeyUser_;
    std::atomic<bool> phoneToIdrive_;
    std::atomic<bool> wheelRepeat_;
    bool telDown_, voiceDown_, voiceSent_;
    uint32_t voiceSinceMs_;
    WheelSkipCallback wheelCb_;
    void* wheelUser_;
    WheelSkip wheel_;
    bool rollerDown_;
    unsigned volumeSteps_, messages_, e5_, events_, sent_;
    cp::CcsDecoder decoder_;
    cp::CcsProtocol protocol_;
    uint8_t pushPrev_[cp::CcsDecoder::kSlots];
    uint32_t held_[16];
    int nHeld_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_EVO_KNOB_HPP
