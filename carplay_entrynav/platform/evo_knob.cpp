// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// iDrive controller, steering wheel buttons, and volume over vMOST mapped to CarPlay HID.
#include "evo_knob.hpp"

#include <poll.h>
#include <unistd.h>

#include <cstdio>
#include <cstring>

#include "evo_log.hpp"

namespace evo {

static const uint8_t kControllerFblock = 0xE5;
static const uint8_t kInstances[] = {0x01, 0x03, 0x05};

bool decodeVolumeLevel(const VmostMsgView& m, VolumeLevel& out) {
    if (m.fblock != kAudioMasterFblock || m.fkt != kVolumeLevelFkt || m.op != 0xC || !m.data || m.len < 5 ||
        !isEntertainmentVolume(m.data[0])) {
        return false;
    }
    const unsigned value = m.data[2], min = m.data[3], max = m.data[4];
    if (max <= min || value < min || value > max) return false;
    out.value = value;
    out.min = min;
    out.max = max;
    return true;
}

int decodeVolumeButton(const VmostMsgView& m, unsigned* steps) {
    if (m.fblock != kVolumeFblock || m.op != 0xC || !m.data) return 0;
    unsigned raw = 0, n = 0;
    if (m.inst == kVolumeCsInstance && m.fkt == kVolumeCsFkt && m.len >= 2) {
        raw = m.data[0];
        n = m.data[1];
    } else if (m.inst == kVolumeMflInstance && m.fkt == kVolumeMflFkt && m.len >= 4) {
        raw = m.data[2];
        n = m.data[3];
    } else {
        return 0;
    }
    if (raw != 1 && raw != 2) return 0;
    if (steps) *steps = n;
    return 1;
}

void normalizePushButtons(const uint8_t* in, size_t n, uint8_t* prev, uint8_t* out) {
    for (size_t i = 0; i < n && i < 8; ++i) {
        const uint8_t v = in[i];
        if (v == 1 || v == 2 || v == 3) prev[i] = 1;
        else if (v == 0 || v == 4) prev[i] = 0;
        out[i] = prev[i];
    }
}

static int decodeMflButton(const VmostMsgView& m, uint16_t fkt) {
    if (m.fblock != kVolumeFblock || m.inst != kVolumeMflInstance || m.fkt != fkt || m.op != 0xC || !m.data ||
        m.len < 1) {
        return -1;
    }
    return m.data[0] == 1 ? 1 : m.data[0] == 0 ? 0 : -1;
}

int decodeTelephoneButton(const VmostMsgView& m) { return decodeMflButton(m, kMflTelephoneFkt); }
int decodeVoiceButton(const VmostMsgView& m) { return decodeMflButton(m, kMflVoiceFkt); }
int decodeRotarySteps(const VmostMsgView& m) {
    if (m.fblock != kVolumeFblock || m.inst != kVolumeMflInstance || m.fkt != kMflRotaryStepsFkt || m.op != 0xC ||
        !m.data || m.len < 1) {
        return 0;
    }
    return rollerSteps(m.data[0]);
}
int decodeRotaryPress(const VmostMsgView& m) { return decodeMflButton(m, kMflRotaryPressFkt); }

bool isAppKey(uint32_t k) { return k == cp::CPK_TEL || k == cp::CPK_NAVIGATION || k == cp::CPK_MEDIA; }
bool isBackKey(uint32_t k) { return k == cp::CPK_BACK || k == cp::CPK_DPAD_LEFT; }

bool ccsEventToHidState(const cp::CcsEvent& ev, cp::ControllerHidState& out) {
    out = cp::ControllerHidState();
    if (ev.kind == 2 && ev.keycode == cp::CPK_ROTARY_CONTROLLER) {
        int d = ev.delta;
        if (d > 127) d = 127;
        if (d < -127) d = -127;
        out.knobSteps = static_cast<int8_t>(d);
        return d != 0;
    }
    if (ev.kind != 1) return false;
    const bool down = ev.down != 0;
    switch (ev.keycode) {
        case cp::CPK_DPAD_CENTER: out.select = down; return true;
        case cp::CPK_BACK: out.back = down; return true;
        case cp::CPK_HOME: out.home = down; return true;
        case cp::CPK_DPAD_UP: out.dpadUp = down; return true;
        case cp::CPK_DPAD_DOWN: out.dpadDown = down; return true;
        case cp::CPK_DPAD_LEFT: out.dpadLeft = down; return true;
        case cp::CPK_DPAD_RIGHT: out.dpadRight = down; return true;
        case cp::CPK_MEDIA_PLAY_PAUSE: out.playPause = down; return true;
        case cp::CPK_MEDIA_NEXT: out.nextTrack = down; return true;
        case cp::CPK_MEDIA_PREVIOUS: out.prevTrack = down; return true;
        case cp::CPK_VOICE: out.siri = down; return true;
        case cp::CPK_TEL:
        case cp::CPK_CALL: out.phoneAccept = down; return true;
        default: return false;
    }
}

void configureHardKeys(cp::CcsDecoder& d) {
    static const char* const local[] = {"MENU", "OPTIONS", "MAP"};
    for (size_t i = 0; i < sizeof(local) / sizeof(local[0]); ++i) {
        d.setSlotKey(cp::CcsDecoder::slotByName(local[i]), 0);
    }
    d.setSlotKey(cp::CcsDecoder::slotByName("COM"), cp::CPK_TEL);
    d.setSlotKey(cp::CcsDecoder::slotByName("NAV"), cp::CPK_NAVIGATION);
    d.setSlotKey(cp::CcsDecoder::slotByName("MEDIA"), cp::CPK_MEDIA);
}

static void vmostCallback(void* msg, void* user) {
    VmostMsgView v;
    if (user && parseVmostMsg(msg, v)) {
        static_cast<EvoKnob*>(user)->onMessage(v);
    }
}

EvoKnob::EvoKnob()
    : mode_(INPUT_OFF),
      cb_(nullptr),
      user_(nullptr),
      started_(false),
      running_(false),
      owned_(false),
      connected_(false),
      gets_(0),
      nRegistered_(0),
      nVolRegistered_(0),
      volCb_(nullptr),
      levelCb_(nullptr),
      levelUser_(nullptr),
      levelRegistered_(false),
      levels_(0),
      keyCb_(nullptr),
      keyUser_(nullptr),
      volUser_(nullptr),
      appKeyCb_(nullptr),
      appKeyUser_(nullptr),
      asideKeyCb_(nullptr),
      asideKeyUser_(nullptr),
      phoneToIdrive_(false),
      wheelRepeat_(false),
      telDown_(false),
      voiceDown_(false),
      voiceSent_(false),
      voiceSinceMs_(0),
      wheelCb_(nullptr),
      wheelUser_(nullptr),
      rollerDown_(false),
      volumeSteps_(0),
      messages_(0),
      e5_(0),
      events_(0),
      sent_(0),
      nHeld_(0) {
    memset(held_, 0, sizeof(held_));
    memset(pushPrev_, 0, sizeof(pushPrev_));
    configureHardKeys(decoder_);
}

EvoKnob::~EvoKnob() { stop(); }

bool EvoKnob::load() { return vmost_.load() == VmostClient::kLoaded; }

bool EvoKnob::start(InputMode mode, Callback cb, void* user) {
    if (started_ || mode == INPUT_OFF) return mode == INPUT_OFF;
    mode_ = mode;
    cb_ = cb;
    user_ = user;
    if (!load()) return false;
    running_ = true;
    if (pthread_create(&thread_, nullptr, threadMain, this) != 0) {
        running_ = false;
        return false;
    }
    started_ = true;
    return true;
}

void EvoKnob::setOwned(bool owned) { owned_ = owned; }

void EvoKnob::stop() {
    if (!started_) return;
    running_ = false;
    pthread_join(thread_, nullptr);
    started_ = false;
}

void EvoKnob::summary() const {
    ELOG("Knob", "summary: mode=%s vmost_msgs=%u e5=%u events=%u sent=%u", inputModeName(mode_), messages_, e5_, events_,
         sent_);
}

void* EvoKnob::threadMain(void* self) {
    static_cast<EvoKnob*>(self)->run();
    return nullptr;
}

void EvoKnob::forwardKey(uint32_t keycode, const char* what) {
    if (!cb_) return;
    cp::CcsEvent e = {1, keycode, 1, 0, what};
    cb_(e, user_);
    e.down = 0;
    cb_(e, user_);
    sent_ += 2;
}

void EvoKnob::onTick(uint32_t nowMs) {
    if (!voiceDown_ || voiceSent_ || nowMs - voiceSinceMs_ < kVoiceHoldMs) return;
    voiceSent_ = true;
    if (mode_ == INPUT_FORWARD && owned_ && cb_ && !phoneToIdrive_) {
        forwardKey(cp::CPK_VOICE, "WHEEL_VOICE");
    }
}

bool EvoKnob::takeHeld(uint32_t keycode) {
    for (int i = 0; i < nHeld_; ++i) {
        if (held_[i] == keycode) {
            held_[i] = held_[--nHeld_];
            return true;
        }
    }
    return false;
}

void EvoKnob::releaseHeldKeys(const char* why) {
    (void)why;
    while (nHeld_ > 0 && cb_) {
        cp::CcsEvent e = {1, held_[--nHeld_], 0, 0, "RELEASE"};
        cb_(e, user_);
        ++sent_;
    }
}

void EvoKnob::onMessage(const VmostMsgView& m) {
    ++messages_;
    if (m.fblock == kAudioMasterFblock) {
        VolumeLevel level;
        if (decodeVolumeLevel(m, level)) {
            ++levels_;
            if (levelCb_) levelCb_(level, levelUser_);
        }
        return;
    }
    if (m.fblock == kVolumeFblock) {
        unsigned steps = 0;
        if (decodeVolumeButton(m, &steps)) {
            ++volumeSteps_;
            if (volCb_) volCb_(steps, volUser_);
        }
        const int tel = decodeTelephoneButton(m);
        if (tel == 1 && !telDown_) {
            telDown_ = true;
            if (mode_ == INPUT_FORWARD && owned_ && cb_ && !phoneToIdrive_) {
                forwardKey(cp::CPK_TEL, "WHEEL_PHONE");
                if (appKeyCb_) appKeyCb_("WHEEL_PHONE", appKeyUser_);
            }
        } else if (tel == 0) {
            telDown_ = false;
        }
        const int voice = decodeVoiceButton(m);
        if (voice == 1 && !voiceDown_) {
            voiceDown_ = true;
            voiceSent_ = false;
            voiceSinceMs_ = monoMs();
        } else if (voice == 0) {
            voiceDown_ = false;
        }
        const int rsteps = decodeRotarySteps(m);
        if (rsteps) {
            wheel_.rolled(rsteps, monoMs());
        }
        const int rpress = decodeRotaryPress(m);
        if (rpress == 1 && !rollerDown_) {
            rollerDown_ = true;
            if (!phoneToIdrive_ && wheelCb_) {
                const int dir = wheel_.pushed(monoMs(), wheelRepeat_);
                if (dir) wheelCb_(dir, wheelUser_);
            }
        } else if (rpress == 0) {
            rollerDown_ = false;
        }
        return;
    }
    if (m.fblock != kControllerFblock || m.op != 0xC || !m.data) return;
    ++e5_;
    if (!protocol_.accept(m.inst, m.fkt)) return;

    uint8_t norm[8];
    const uint8_t* payload = m.data;
    if (m.inst == cp::CcsDecoder::kInstance && (m.fkt == 0xC47 || m.fkt == 0xC4F)) {
        normalizePushButtons(m.data, m.len, pushPrev_, norm);
        payload = norm;
    }

    cp::CcsEvent ev[8];
    const int ne = decoder_.feed(m.fblock, m.inst, m.fkt, m.op, payload, m.len, ev, 8);
    for (int i = 0; i < ne; ++i) {
        ++events_;
        if (ev[i].kind == 1 && !ev[i].keycode) {
            if (ev[i].down && keyCb_) keyCb_(ev[i].what, keyUser_);
            continue;
        }
        if (ev[i].kind == 1 && isAppKey(ev[i].keycode) && !owned_) {
            if (ev[i].down && asideKeyCb_) asideKeyCb_(ev[i].what, asideKeyUser_);
            continue;
        }
        if (ev[i].kind == 1 && phoneToIdrive_ && (ev[i].keycode == cp::CPK_TEL || ev[i].keycode == cp::CPK_CALL)) {
            continue;
        }
        if (mode_ != INPUT_FORWARD || !owned_ || !cb_) continue;
        if (ev[i].kind == 1) {
            if (ev[i].down) {
                if (nHeld_ < 16) held_[nHeld_++] = ev[i].keycode;
            } else if (!takeHeld(ev[i].keycode)) {
                continue;
            }
        }
        cb_(ev[i], user_);
        ++sent_;
        if (ev[i].kind == 1 && ev[i].down && (isAppKey(ev[i].keycode) || isBackKey(ev[i].keycode)) && appKeyCb_) {
            appKeyCb_(ev[i].what, appKeyUser_);
        }
    }
}

void EvoKnob::run() {
    if (vmost_.connect(vmostCallback, this, 0) != 0) {
        ELOG("Knob", "vmostd refused connection");
        return;
    }
    connected_ = true;
    nRegistered_ = 0;
    for (unsigned i = 0; i < sizeof(kInstances); ++i) {
        if (vmost_.shadowRegister(kControllerFblock, kInstances[i]) == 0) {
            registered_[nRegistered_++] = kInstances[i];
        }
    }
    auto sendGet = [&](uint8_t fb, uint8_t inst, uint16_t fkt, const uint8_t* data = nullptr, uint16_t len = 0) {
        static const uint8_t dummy[4] = {0, 0, 0, 0};
        VmostMsgOut m;
        buildVmostGet(m, fb, inst, fkt, data ? data : dummy, len);
        return vmost_.send(&m) == 0;
    };
    static const uint16_t kCcs35up[] = {0xC46, 0xC47, 0xC4F};
    for (unsigned i = 0; nRegistered_ && i < 3; ++i) {
        if (sendGet(kControllerFblock, cp::CcsDecoder::kInstance, kCcs35up[i])) ++gets_;
    }
    if (nRegistered_) protocol_.ccs35upAsked(monoMs());

    int fd = -1;
    if (!nRegistered_ || vmost_.fileDescriptorGet(&fd) != 0 || fd < 0) {
        ELOG("Knob", "no usable registration: controller not read");
    } else {
        nVolRegistered_ = 0;
        if (vmost_.shadowRegister(kVolumeFblock, kVolumeCsInstance) == 0) {
            volRegistered_[nVolRegistered_++] = kVolumeCsInstance;
            sendGet(kVolumeFblock, kVolumeCsInstance, kVolumeCsFkt);
        }
        if (vmost_.shadowRegister(kVolumeFblock, kVolumeMflInstance) == 0) {
            volRegistered_[nVolRegistered_++] = kVolumeMflInstance;
            sendGet(kVolumeFblock, kVolumeMflInstance, kVolumeMflFkt);
            sendGet(kVolumeFblock, kVolumeMflInstance, kMflTelephoneFkt);
            sendGet(kVolumeFblock, kVolumeMflInstance, kMflVoiceFkt);
            sendGet(kVolumeFblock, kVolumeMflInstance, kMflRotaryStepsFkt);
            sendGet(kVolumeFblock, kVolumeMflInstance, kMflRotaryPressFkt);
            wheel_.reset(monoMs());
        }
        levelRegistered_ = (vmost_.shadowRegister(kAudioMasterFblock, kAudioMasterInstance) == 0);
        if (levelRegistered_) {
            static const uint8_t record[2] = {0x01, 0x00};
            sendGet(kAudioMasterFblock, kAudioMasterInstance, kVolumeLevelFkt, record, sizeof(record));
        }
        while (running_) {
            struct pollfd p = {fd, POLLIN, 0};
            const int r = poll(&p, 1, 100);
            if (r < 0) break;
            if (r > 0 && (p.revents & (POLLERR | POLLHUP | POLLNVAL))) break;
            if (r > 0 && (p.revents & POLLIN)) {
                if (vmost_.processMessages() != 0) {
                    connected_ = false;
                    break;
                }
            }
            if (!owned_) releaseHeldKeys("picture gone");
            onTick(monoMs());
            if (protocol_.olderDue(monoMs())) {
                for (unsigned i = 0; i < 2; ++i) {
                    sendGet(kControllerFblock, kCcsFallbackInstance, kCcsFallbackFunctions[i]);
                }
            }
        }
    }
    releaseHeldKeys("controller reading stopped");
    if (connected_) {
        if (levelRegistered_) vmost_.shadowDeregister(kAudioMasterFblock, kAudioMasterInstance);
        for (int i = 0; i < nVolRegistered_; ++i) vmost_.shadowDeregister(kVolumeFblock, volRegistered_[i]);
        for (int i = 0; i < nRegistered_; ++i) vmost_.shadowDeregister(kControllerFblock, registered_[i]);
        vmost_.disconnect();
        connected_ = false;
    }
}

}  // namespace evo
