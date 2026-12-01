// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// The cp-entrynav service's state, callbacks, and wired USB/NCM/RTSP transport loop.
#include "service_app.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "cp_mdns.hpp"
#include "cp_usb_protocol.hpp"
#include "evo_log.hpp"
#include "../nbt_carplay/nbt_carplay_runner.hpp"
#include "service_contract.hpp"
#include "tmp_file.hpp"
#include "usb_gadget_carplay.hpp"
#include "usb_ncm_tap.hpp"

namespace evo {

namespace {

int createTcpListenSocket(uint16_t port) {
    const int fd = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        const int off = 0;
        const int on = 1;
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof(off));
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        sockaddr_in6 addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin6_family = AF_INET6;
        addr.sin6_port = htons(port);
        addr.sin6_addr = in6addr_any;
        if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && listen(fd, 4) == 0) {
            return fd;
        }
        close(fd);
    }
    const int v4 = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (v4 < 0) return -1;
    const int on = 1;
    setsockopt(v4, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in addr4;
    memset(&addr4, 0, sizeof(addr4));
    addr4.sin_family = AF_INET;
    addr4.sin_port = htons(port);
    addr4.sin_addr.s_addr = INADDR_ANY;
    if (bind(v4, reinterpret_cast<sockaddr*>(&addr4), sizeof(addr4)) == 0 && listen(v4, 4) == 0) {
        return v4;
    }
    close(v4);
    return -1;
}

int createUdpSocket(uint16_t port) {
    const int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        return fd;
    }
    close(fd);
    return -1;
}

uint64_t currentNtp64() {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    const uint64_t ntpSec = static_cast<uint64_t>(ts.tv_sec) + 2208988800ULL;
    const uint64_t ntpFrac = (static_cast<uint64_t>(ts.tv_nsec) << 32) / 1000000000ULL;
    return (ntpSec << 32) | (ntpFrac & 0xFFFFFFFFULL);
}

class PosixCarPlayTransport : public cp::CarPlayTransport {
public:
    PosixCarPlayTransport() : usbIo_(nullptr), gadget_(nullptr), epOut_(0), rtspFd_(-1), eventFd_(-1), mainAudioFd_(-1) {
        pthread_mutex_init(&txMu_, nullptr);
    }
    ~PosixCarPlayTransport() override { pthread_mutex_destroy(&txMu_); }

    void attachUsb(AppleUsbIo* io, uint8_t epOut) {
        pthread_mutex_lock(&txMu_);
        usbIo_ = io;
        gadget_ = nullptr;
        epOut_ = epOut;
        pthread_mutex_unlock(&txMu_);
    }

    void attachGadget(UsbGadgetCarPlay* g) {
        pthread_mutex_lock(&txMu_);
        gadget_ = g;
        usbIo_ = nullptr;
        epOut_ = 0;
        pthread_mutex_unlock(&txMu_);
    }

    void attachRtsp(int fd) {
        pthread_mutex_lock(&txMu_);
        rtspFd_ = fd;
        pthread_mutex_unlock(&txMu_);
    }

    void attachEvent(int fd) {
        pthread_mutex_lock(&txMu_);
        eventFd_ = fd;
        pthread_mutex_unlock(&txMu_);
    }

    void attachMainAudio(int fd) {
        pthread_mutex_lock(&txMu_);
        mainAudioFd_ = fd;
        pthread_mutex_unlock(&txMu_);
    }

    bool sendIap2(const uint8_t* data, size_t len) override {
        pthread_mutex_lock(&txMu_);
        AppleUsbIo* io = usbIo_;
        UsbGadgetCarPlay* g = gadget_;
        const uint8_t ep = epOut_;
        pthread_mutex_unlock(&txMu_);
        if (!data || !len) return false;
        if (g) return g->writeIap2(data, len) == static_cast<int>(len);
        if (!io || !ep) return false;
        return io->writeBulkOrInterrupt(ep, data, len, 1000) == static_cast<int>(len);
    }

    bool sendRtsp(const uint8_t* data, size_t len) override {
        pthread_mutex_lock(&txMu_);
        const int fd = rtspFd_;
        pthread_mutex_unlock(&txMu_);
        return sendAll(fd, data, len);
    }

    bool sendEvent(const uint8_t* data, size_t len) override {
        pthread_mutex_lock(&txMu_);
        const int fd = (eventFd_ >= 0) ? eventFd_ : rtspFd_;
        pthread_mutex_unlock(&txMu_);
        return sendAll(fd, data, len);
    }

    bool sendMainAudio(const uint8_t* data, size_t len) override {
        pthread_mutex_lock(&txMu_);
        const int fd = mainAudioFd_;
        pthread_mutex_unlock(&txMu_);
        return sendAll(fd, data, len);
    }

private:
    static bool sendAll(int fd, const uint8_t* data, size_t len) {
        if (fd < 0 || !data || !len) return false;
        size_t off = 0;
        while (off < len) {
            const ssize_t w = send(fd, data + off, len - off, 0);
            if (w <= 0) return false;
            off += static_cast<size_t>(w);
        }
        return true;
    }

    pthread_mutex_t txMu_;
    AppleUsbIo* usbIo_;
    UsbGadgetCarPlay* gadget_;
    uint8_t epOut_;
    int rtspFd_;
    int eventFd_;
    int mainAudioFd_;
};

void writeTouchFile(const char* path) {
    const int fd = replaceTmpFile(path, 0644);
    if (fd >= 0) close(fd);
}

}  // namespace

ServiceApp::ServiceApp(bool videoOn, volatile sig_atomic_t* quit)
    : panelWidth(cp::kDefaultPanelWidth),
      panelHeight(cp::kDefaultPanelHeight),
      videoEnabled(videoOn),
      stopping(false),
      ready(false),
      focus(true),
      reverse(false),
      awaitShow(false),
      asking(false),
      inCall(false),
      nightMode(false),
      usbPhone(false),
      sessionActive(false),
      sessionStreaming(false),
      activeSession(nullptr),
      quit_(quit) {
    pthread_mutex_init(&mu, nullptr);
    pthread_mutex_init(&videoMu, nullptr);
}

ServiceApp::~ServiceApp() {
    pill.stop();
    mic.stop();
    audio.stop();
    video.stop();
    pthread_mutex_destroy(&mu);
    pthread_mutex_destroy(&videoMu);
}

void ServiceApp::markReady() {
    pthread_mutex_lock(&mu);
    ready = true;
    pthread_mutex_unlock(&mu);
}

void ServiceApp::requestStop() {
    pthread_mutex_lock(&mu);
    stopping = true;
    pthread_mutex_unlock(&mu);
    nbtCarPlayRequestStop();
}

void ServiceApp::applyDayNight(int v) {
    if (v != 1 && v != 2) return;
    const bool night = (v == 2);
    pthread_mutex_lock(&mu);
    const bool changed = (nightMode != night);
    nightMode = night;
    cpConfig.nightMode = night;
    cp::CarPlaySession* s = activeSession;
    pthread_mutex_unlock(&mu);
    if (changed && s) {
        s->setNightMode(night);
    }
}

ServiceApp::Turn ServiceApp::turn() {
    Turn t;
    const uint32_t nowMs = monoMs();
    pthread_mutex_lock(&mu);
    t.active = sessionActive;
    t.streaming = sessionStreaming;
    if (t.active && asking && !focus && aside.expired(nowMs, reverse || inCall)) {
        focus = true;
        asking = false;
        awaitShow = false;
    }
    t.onScreen = videoEnabled && t.active && focus && !reverse;
    t.asks = t.active && asking && !focus;
    const PeekTiming::Picture picture = peek.turn(nowMs, t.onScreen);
    t.shown = picture.shown;
    if (!t.shown) pill.hide();
    pthread_mutex_unlock(&mu);

    if (videoEnabled) {
        pthread_mutex_lock(&videoMu);
        video.setVisible(t.shown);
        if (t.shown && !video.setOpacity(picture.opacity) && picture.opacity < 1.f) {
            pthread_mutex_lock(&mu);
            peek.refuseOpacity(monoMs(), nowMs);
            pthread_mutex_unlock(&mu);
        }
        t.pictureUp = video.isVisible();
        t.pictureStarted = video.isReady();
        pthread_mutex_unlock(&videoMu);
    }
    return t;
}

void ServiceApp::onCommand(const ControlCommand& c, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    if (c.verb == "quit") {
        a->requestStop();
        if (a->quit_) *a->quit_ = 1;
        return;
    }
    if (c.verb == "show") {
        pthread_mutex_lock(&a->mu);
        a->focus = true;
        a->asking = false;
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "hide") {
        pthread_mutex_lock(&a->mu);
        a->focus = false;
        a->asking = false;
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "await") {
        pthread_mutex_lock(&a->mu);
        a->awaitShow = true;
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "gear") {
        pthread_mutex_lock(&a->mu);
        a->reverse = (c.arg == 1);
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "daynight") {
        a->applyDayNight(c.arg);
    } else if (c.verb == "call") {
        pthread_mutex_lock(&a->mu);
        a->inCall = (c.arg != 0);
        a->knob.setPhoneToIdrive(a->inCall);
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "popup") {
        pthread_mutex_lock(&a->mu);
        a->peek.popup(monoMs(), c.arg != 0);
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "drivemode") {
        pthread_mutex_lock(&a->mu);
        a->peek.driveMode(monoMs());
        pthread_mutex_unlock(&a->mu);
    } else if (c.verb == "carsource") {
        a->audio.carSource(c.arg);
    }
}

void ServiceApp::onTouch(const cp::TouchEventOut& ev, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a || !a->activeSession || ev.n <= 0) return;
    const bool down = (ev.action == 0 || ev.action == 2 || ev.action == 5);
    const cp::TouchPointOut& p = ev.p[ev.index >= 0 && ev.index < ev.n ? ev.index : 0];
    a->activeSession->sendTouch(down, static_cast<uint8_t>(p.id), static_cast<uint16_t>(p.x),
                                static_cast<uint16_t>(p.y));
}

void ServiceApp::onKnob(const cp::CcsEvent& ev, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    cp::ControllerHidState hid;
    if (!ccsEventToHidState(ev, hid)) return;
    if (nbtCarPlayIsActive()) {
        nbtCarPlaySendController(hid);
        return;
    }
    if (a->activeSession) a->activeSession->sendController(hid);
}

void ServiceApp::onVolume(unsigned steps, void* user) {
    (void)steps;
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    pthread_mutex_lock(&a->mu);
    const uint32_t now = monoMs();
    a->volume.volumeKey(now);
    (void)a->peek.volumeKey(now, a->pill.ready());
    pthread_mutex_unlock(&a->mu);
}

void ServiceApp::onVolumeLevel(const VolumeLevel& level, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    pthread_mutex_lock(&a->mu);
    const uint32_t now = monoMs();
    const bool show = a->volume.level(level.value, level.min, level.max, false, now);
    const bool showPill = show && a->peek.volumeLevel(a->pill.ready());
    pthread_mutex_unlock(&a->mu);
    if (showPill) {
        a->pill.show(level.value, level.min, level.max);
    }
}

void ServiceApp::onHardKey(const char* name, void* user) {
    (void)name;
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    pthread_mutex_lock(&a->mu);
    a->focus = false;
    pthread_mutex_unlock(&a->mu);
}

void ServiceApp::onAppKey(const char* name, void* user) {
    (void)name;
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a) writeTouchFile(contract::kAppKeyFile);
}

void ServiceApp::onAsideKey(const char* name, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a || !name || strcmp(name, "MEDIA") != 0) return;
    if (a->audio.holdsRoute()) writeTouchFile(contract::kMediaJumpFile);
}

void ServiceApp::onWheelSkip(int direction, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    if (nbtCarPlayIsActive()) {
        nbtCarPlaySendMediaSkip(direction);
        return;
    }
    if (!a->activeSession) return;
    cp::ControllerHidState hid;
    if (direction > 0) hid.nextTrack = true;
    else hid.prevTrack = true;
    a->activeSession->sendController(hid);
    cp::ControllerHidState rel;
    a->activeSession->sendController(rel);
}

void ServiceApp::onCodecConfig(const uint8_t* annexB, size_t len, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a && a->videoEnabled) a->video.postCodecConfig(annexB, len);
}

void ServiceApp::onVideoFrame(const uint8_t* annexB, size_t len, uint64_t pts, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a && a->videoEnabled) a->video.postVideoFrame(annexB, len, pts);
}

void ServiceApp::onAudioPcm(cp::AudioStreamKind kind, const uint8_t* pcmLe, size_t len, uint32_t ts, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a) EvoAudio::onPcm(kind, pcmLe, len, ts, &a->audio);
}

void ServiceApp::onMicRequested(bool open, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (a) a->mic.request(open);
}

void ServiceApp::onMicData(const uint8_t* pcmLe, size_t len, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    if (nbtCarPlayIsActive()) {
        nbtCarPlayFeedMicPcm(pcmLe, len);
        return;
    }
    if (a->activeSession) {
        a->activeSession->sendMicPcm(pcmLe, len);
    }
}

void ServiceApp::onSessionState(bool active, bool streaming, void* user) {
    ServiceApp* a = static_cast<ServiceApp*>(user);
    if (!a) return;
    a->sessionActive = active;
    a->sessionStreaming = streaming;
    if (!active) a->audio.sessionEnded();
}

void ServiceApp::onSessionLog(const char* line, void* user) {
    (void)user;
    if (line) ELOG("CarPlay", "%s", line);
}

void* ServiceApp::usbLoopThread(void* user) {
    static_cast<ServiceApp*>(user)->runUsbLoop();
    return nullptr;
}

void ServiceApp::runUsbLoop() {
    LinuxUsbCarPlayBus bus;
    UsbCarPlayLink link(bus, onSessionLog, this);
    LinuxSystemOps sysOps;

    std::string udevErr;
    if (!installCpUdevRule(kCpUdevRuleDir, udevErr)) {
        ELOG("Usb", "udev rule warning: %s", udevErr.c_str());
    }

    bool auxInSuspended = false;
    while (!stopping && !(quit_ && *quit_)) {
        const bool present = link.iphonePresent();
        usbPhone = present;
        const bool pauseAuxIn = (access(contract::kKeepAuxInUcm, F_OK) != 0);
        if (present && pauseAuxIn && !auxInSuspended) {
            suspendAuxInUcm(sysOps, true);
            auxInSuspended = true;
        } else if (!present && auxInSuspended) {
            resumeAuxInUcm(sysOps, true);
            auxInSuspended = false;
        }

        if (!present) {
            usleep(400000);
            continue;
        }

        // Apply DRA72x IRQ isolation while USB/NCM carries CarPlay traffic
        if (access(contract::kNoIrqIsolation, F_OK) != 0) {
            IrqGuardReport irqRep;
            applyDra72xIrqAffinity(sysOps, static_cast<int>(getpid()), irqRep);
        }

        if (videoEnabled) {
            pthread_mutex_lock(&videoMu);
            const bool vidOk = video.init(videoConfig) && video.start();
            pthread_mutex_unlock(&videoMu);
            if (!vidOk) {
                ELOG("ServiceApp", "video start failed; retrying");
                if (pauseAuxIn && auxInSuspended) {
                    resumeAuxInUcm(sysOps, true);
                    auxInSuspended = false;
                }
                usleep(1000000);
                continue;
            }
        }

        const bool ran = runNbtCarPlaySession(this, quit_, static_cast<int>(panelWidth), static_cast<int>(panelHeight));

        if (videoEnabled) {
            pthread_mutex_lock(&videoMu);
            video.stop();
            pthread_mutex_unlock(&videoMu);
        }
        if (auxInSuspended && !link.iphonePresent()) {
            resumeAuxInUcm(sysOps, true);
            auxInSuspended = false;
        }
        if (!stopping && !(quit_ && *quit_)) {
            usleep(ran ? 400000 : 1500000);
        }
    }
    if (auxInSuspended) resumeAuxInUcm(sysOps, true);
    removeCpUdevRule(kCpUdevRuleDir);
}

}  // namespace evo
