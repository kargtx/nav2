// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The cp-entrynav service's state, transport threads, video/audio/input wiring, and iDrive app control.
#ifndef CP_ENTRYNAV_PLATFORM_SERVICE_APP_HPP
#define CP_ENTRYNAV_PLATFORM_SERVICE_APP_HPP

#include <pthread.h>
#include <signal.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>

#include "aside_wait.hpp"
#include "carplay_session.hpp"
#include "evo_audio.hpp"
#include "evo_control.hpp"
#include "evo_irq_guard.hpp"
#include "evo_knob.hpp"
#include "evo_mic.hpp"
#include "evo_pill.hpp"
#include "evo_touch.hpp"
#include "evo_video.hpp"
#include "media_key_jump.hpp"
#include "mfi_auth.hpp"
#include "peek_timing.hpp"
#include "usb_carplay.hpp"
#include "volume_filter.hpp"

namespace evo {

class ServiceApp {
public:
    struct Turn {
        bool active;
        bool streaming;
        bool onScreen;
        bool asks;
        bool shown;
        bool pictureUp;
        bool pictureStarted;
        Turn()
            : active(false),
              streaming(false),
              onScreen(false),
              asks(false),
              shown(false),
              pictureUp(false),
              pictureStarted(false) {}
    };

    ServiceApp(bool videoEnabled, volatile sig_atomic_t* quit);
    ~ServiceApp();

    void markReady();
    void requestStop();
    Turn turn();
    void applyDayNight(int v);

    // Callbacks wired to EvoControl, EvoTouch, EvoKnob, and CarPlaySession
    static void onCommand(const ControlCommand& c, void* user);
    static void onTouch(const cp::TouchEventOut& ev, void* user);
    static void onKnob(const cp::CcsEvent& ev, void* user);
    static void onVolume(unsigned steps, void* user);
    static void onVolumeLevel(const VolumeLevel& level, void* user);
    static void onHardKey(const char* name, void* user);
    static void onAppKey(const char* name, void* user);
    static void onAsideKey(const char* name, void* user);
    static void onWheelSkip(int direction, void* user);

    static void onCodecConfig(const uint8_t* annexB, size_t len, void* user);
    static void onVideoFrame(const uint8_t* annexB, size_t len, uint64_t pts, void* user);
    static void onAudioPcm(cp::AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user);
    static void onMicRequested(bool open, void* user);
    static void onMicData(const uint8_t* pcmLe, size_t len, void* user);
    static void onSessionState(bool active, bool streaming, void* user);
    static void onSessionLog(const char* line, void* user);

    // Main USB + CarPlay network loop thread
    static void* usbLoopThread(void* user);

    EvoVideo video;
    EvoAudio audio;
    EvoMic mic;
    EvoTouch touch;
    EvoKnob knob;
    EvoControl control;
    EvoVideoConfig videoConfig;
    uint32_t panelWidth;
    uint32_t panelHeight;
    bool videoEnabled;

    pthread_mutex_t mu;
    pthread_mutex_t videoMu;
    bool stopping;
    bool ready;
    bool focus;
    bool reverse;
    bool awaitShow;
    bool asking;
    bool inCall;
    bool nightMode;
    AsideWait aside;
    MediaKeyJump mediaJump;
    PeekTiming peek;
    EvoPill pill;
    VolumeFilter volume;
    std::atomic<bool> usbPhone;
    std::atomic<bool> sessionActive;
    std::atomic<bool> sessionStreaming;

    cp::CarPlayAccessoryConfig cpConfig;
    std::unique_ptr<cp::MfiAuthProvider> mfi;
    cp::CarPlaySession* activeSession;

private:
    void runUsbLoop();
    volatile sig_atomic_t* quit_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_SERVICE_APP_HPP
