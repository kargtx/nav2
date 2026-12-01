// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// libCPEntryNav.so: Wired Apple CarPlay as a native iDrive PluginApp on EntryNav2.
#include <dlfcn.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../platform/evo_irq_guard.hpp"
#include "../platform/service_contract.hpp"
#include "app_guards.hpp"
#include "app_log.hpp"
#include "bmw_framework.hpp"
#include "car_signals.hpp"
#include "hold_machine.hpp"
#include "log_profile.hpp"
#include "mono_clock.hpp"
#include "rhmi_ids.hpp"
#include "service_link.hpp"
#include "service_state.hpp"

namespace evo {
namespace app {

namespace {

const unsigned kStatusPollMs = 1000;
const off_t kServiceLogLimit = 1024 * 1024;
const unsigned kSpinMs = 200;

bmw::PluginApp* g_app = nullptr;
bmw::PluginApp* g_runApp = nullptr;
long g_initTime = 0;

class AppHoldIo : public HoldIo {
public:
    void triggerEvent(unsigned event) override {
        if (g_app) g_app->triggerEvent(event);
    }
    void ownPopup(bool open) override {
        if (g_app) g_app->triggerEvent(kEvOwnPopup, bmw::Parcel(open));
    }
    void send(const char* message) override { sendToService(message); }
    void log(const char* line) override { alog("%s", line); }
    ServiceState readService() override { return readServiceState(); }
    bool appKeyAge(long* ageS) override {
        struct stat st;
        if (stat(contract::kAppKeyFile, &st) != 0) return false;
        *ageS = static_cast<long>(time(nullptr) - st.st_mtime);
        return true;
    }
    void removeAppKey() override { unlink(contract::kAppKeyFile); }
};

AppHoldIo g_holdIo;
HoldMachine g_hold(g_holdIo);

bool onCpFocus(void*, const bmw::Parcel& p) {
    g_hold.aaFocus(parcelBool(p));
    return true;
}

bool onCpVisible(void*, const bmw::Parcel& p) {
    g_hold.aaVisible(parcelBool(p), monoSeconds());
    return true;
}

bool menuFocus(unsigned state, const bmw::Parcel& p) {
    g_hold.menuFocus(state, parcelBool(p), monoSeconds(), monoMs());
    return true;
}

bool onMenuFocus(void*, const bmw::Parcel& p) { return menuFocus(kMenuState, p); }
bool onHelpFocus(void*, const bmw::Parcel& p) { return menuFocus(kHelpState, p); }

AppRunnable g_spinRunnable;
bool g_spinWanted = false, g_spinRunning = false;
unsigned g_spinFrame = 0;

void spinRun(void*) {
    bmw::PluginApp* app = g_runApp;
    if (!app) {
        g_spinRunning = false;
        return;
    }
    if (!g_spinWanted) {
        bmw::ImageID icon(kImgEntryIcon);
        app->updateModel(kEntryImageModel, icon);
        g_spinRunning = false;
        return;
    }
    bmw::ImageID frame(kImgSpinFirst + (g_spinFrame++ % kSpinFrames));
    app->updateModel(kEntryImageModel, frame);
    postRunnable(app, g_spinRunnable, kSpinMs);
}

void setConnectingAnimation(bmw::PluginApp* app, bool on) {
    if (on == g_spinWanted) return;
    g_spinWanted = on;
    bmw::Parcel busy(on);
    app->setProperty(kStartButton, kPropWaiting, busy);
    if (on && !g_spinRunning) {
        makeRunnable(g_spinRunnable, &spinRun);
        g_spinRunning = true;
        postRunnable(app, g_spinRunnable, kSpinMs);
    }
}

bool g_autostartShown = false;
void showAutostart(bmw::PluginApp* app) {
    app->updateModel(kAutostartModel, autostartOn());
    g_autostartShown = true;
}

bool guardedByOverlay(const char* what) {
    ServiceState d = readServiceState();
    if (d.onScreen()) {
        alog("%s ignored: CarPlay is on screen", what);
        return true;
    }
    return false;
}

bool readyToShow(const ServiceState& d) {
    return d.pid > 0 && !strcmp(d.state, "connected") && !stopInProgress() && !callActive() &&
           lastGear() != kReverseGear;
}

void startServiceOrShow() {
    ServiceState d = readServiceState();
    if (d.pid > 0) {
        g_hold.requestShow();
    } else if (d.pid == 0) {
        launchService();
    }
}

bool onStartRow(void*, const bmw::Parcel&) {
    if (stopInProgress()) return true;
    forgetBootGuard();
    if (readyToShow(readServiceState())) {
        g_hold.showAndHold("Open row", monoSeconds());
        return true;
    }
    startServiceOrShow();
    return true;
}

bool onStopRow(void*, const bmw::Parcel&) {
    if (stopInProgress() || guardedByOverlay("stop")) return true;
    beginStop();
    return true;
}

bool onBtResetRow(void*, const bmw::Parcel&) {
    alog("menu: Reset Bluetooth / USB triggered");
    LinuxSystemOps ops;
    resetBluetoothGpio219(ops);
    resumeAuxInUcm(ops, true);
    return true;
}

bool onEntry(void* self, const bmw::Parcel&) {
    bmw::PluginApp* app = static_cast<bmw::PluginApp*>(self);
    ServiceState d = readServiceState();
    if (access(contract::kEntryDirect, F_OK) == 0 && readyToShow(d)) {
        g_hold.showAndHold("entry button", monoSeconds());
        return true;
    }
    app->triggerEvent(kEvOpenMenu);
    if (d.pid == 0 && !stopInProgress()) {
        forgetBootGuard();
        startServiceOrShow();
    }
    return true;
}

bool onAutostartToggle(void*, const bmw::Parcel&) {
    if (guardedByOverlay("start automatically")) {
        if (g_runApp) showAutostart(g_runApp);
        return true;
    }
    toggleAutostart();
    if (g_runApp) showAutostart(g_runApp);
    return true;
}

AppRunnable g_statusRunnable;
unsigned g_shownText = kTextDefault;
unsigned g_shownRow = kTextStart;

void statusRun(void*) {
    bmw::PluginApp* app = g_runApp;
    if (!app) return;
    if (!g_autostartShown) showAutostart(app);
    resetGuardsWhenStable(g_initTime);
    boundServiceLog(contract::kServiceLog, contract::kServiceLogOld, kServiceLogLimit);
    serviceStop();
    serviceAutostart(g_initTime);

    ServiceState d = readServiceState();
    const bool connecting = d.is("connecting");
    const bool connected = d.is("connected");
    const bool waiting = d.is("waiting");
    unsigned want = connecting ? kTextConnecting : waiting ? kTextWaiting : kTextDefault;
    if (want != g_shownText) {
        bmw::TextID text(want);
        app->updateModel(kEntryTextModel, text);
        g_shownText = want;
    }
    setConnectingAnimation(app, connecting);

    static int s_stopShown = -1;
    const int stopWanted = d.pid != 0 ? 1 : 0;
    if (stopWanted != s_stopShown) {
        bmw::Parcel visible(stopWanted != 0);
        app->setProperty(kStopButton, kPropVisible, visible);
        s_stopShown = stopWanted;
    }
    g_hold.tellService(d);
    unsigned row = connected ? kTextRowOpen : connecting ? kTextRowConnecting : waiting ? kTextRowWaiting : kTextStart;
    if (row != g_shownRow) {
        bmw::TextID text(row);
        app->updateModel(kStartRowModel, text);
        g_shownRow = row;
    }
    g_hold.poll(d, monoSeconds());
    postRunnable(app, g_statusRunnable, kStatusPollMs);
}

AppRunnable g_subRunnable;
void subscribeRun(void*) {
    if (g_runApp) subscribeCarSignals(g_runApp, g_hold);
}

bool appOnInit(bmw::PluginApp* self) {
    addAction(self, kActStart, &onStartRow);
    addAction(self, kActStop, &onStopRow);
    addAction(self, kActEntry, &onEntry);
    addAction(self, kActAutostart, &onAutostartToggle);
    addAction(self, kActBtReset, &onBtResetRow);
    addStateHandler(self, kMenuState, kHandlerFocus, &onMenuFocus);
    addStateHandler(self, kHelpState, kHandlerFocus, &onHelpFocus);
    addStateHandler(self, kCpState, kHandlerFocus, &onCpFocus);
    addStateHandler(self, kCpState, kHandlerVisible, &onCpVisible);
    g_initTime = monoSeconds();
    const bool ok = self->onInit();
    g_runApp = self;
    makeRunnable(g_subRunnable, &subscribeRun);
    postRunnable(self, g_subRunnable, 1500);
    makeRunnable(g_statusRunnable, &statusRun);
    postRunnable(self, g_statusRunnable, 2000);
    return ok;
}

void appOnError(bmw::PluginApp*, unsigned code, const bmw::BasicString<char>& text) {
    alog("onError %u: %s", code, text.raw() ? text.raw() : "(null)");
}

void appOnFinalize(bmw::PluginApp* self) {
    g_runApp = nullptr;
    self->onFinalize();
}

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                          const bmw::Bundle& config) {
    mkdir(contract::kDataDir, 0755);
    if (appDisabled() || !crashGuardAllows() || g_app) return nullptr;
    const PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
    void* base = nullptr;
    bmw::PluginApp* app = newPluginApp(dispatcher, name, params, config, hooks, &base);
    g_app = app;
    return app;
}

void destroyApp(void* app) {
    if (!app) return;
    deletePluginApp(app);
    if (app == g_app) g_app = nullptr;
}

__attribute__((constructor)) void libraryLoaded() {
    mkdir(contract::kDataDir, 0755);
    countLoad();
}

}  // namespace
}  // namespace app
}  // namespace evo

extern "C" {
struct EntryPluginAppInfo {
    uint16_t versionMajor;
    uint16_t versionMinor;
    const char* name;
    const char* vendor;
    uint32_t rhmiInterfaceVersion;
    bmw::PluginApp* (*create)(bmw::IDispatcher&, const char*, const bmw::Bundle&, const bmw::Bundle&);
    void (*destroy)(void*);
};
__attribute__((visibility("default"))) EntryPluginAppInfo pluginAppInfo = {
    1, 0, "CarPlay (USB)", "CPEntryNav", 1, &evo::app::createApp, &evo::app::destroyApp};
}
