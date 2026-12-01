#include "../common/bmw_framework.hpp"
#include "../common/diag_ipc.hpp"

#include <cstdio>
#include <string>

namespace {

bmw::PluginApp* g_app = nullptr;
bmw::PluginApp* g_runApp = nullptr;
entrynav::hmi::AppRunnable g_pollRunnable;

bool g_liveEnabled = false;
bool g_pollScheduled = false;
double g_peakBar = 0.0;
double g_peakPsi = 0.0;

const unsigned kModelStatus  = 40;
const unsigned kModelBoost   = 41;
const unsigned kModelRpmLoad = 42;
const unsigned kModelTemps   = 43;
const unsigned kModelIatVolt = 44;

void updateTelemetryOnce() {
    if (!g_app) return;
    std::string json = entrynav::ipc::sendCommand("BOOST_LIVE");
    if (json.empty()) {
        g_app->updateModel(kModelStatus, "Daemon unreachable (/opt/entrynav_apps/bin/entrynav_diagd)");
        return;
    }
    if (!entrynav::ipc::jsonBool(json, "ok")) {
        std::string err = entrynav::ipc::jsonStr(json, "err");
        std::string msg = "DME offline: " + (err.empty() ? "Turn ignition ON / start engine" : err);
        g_app->updateModel(kModelStatus, msg.c_str());
        return;
    }

    double bar  = entrynav::ipc::jsonDouble(json, "bar", 0.0);
    double psi  = entrynav::ipc::jsonDouble(json, "psi", 0.0);
    int rpm     = entrynav::ipc::jsonInt(json, "rpm", 0);
    int load    = entrynav::ipc::jsonInt(json, "load", 0);
    int oil     = entrynav::ipc::jsonInt(json, "oil", 0);
    bool hasOil = entrynav::ipc::jsonBool(json, "has_oil");
    int coolant = entrynav::ipc::jsonInt(json, "coolant", 0);
    int iat     = entrynav::ipc::jsonInt(json, "iat", 0);
    double volt = entrynav::ipc::jsonDouble(json, "volt", 0.0);

    if (bar > g_peakBar) {
        g_peakBar = bar;
        g_peakPsi = psi;
    }

    char lineStatus[96];
    snprintf(lineStatus, sizeof(lineStatus), "BoostDeck [%s] | DME 0x12",
             g_liveEnabled ? "LIVE" : "PAUSED");
    g_app->updateModel(kModelStatus, lineStatus);

    char lineBoost[128];
    snprintf(lineBoost, sizeof(lineBoost), "Boost: %+.2f bar (%+.1f psi)  |  Peak: %+.2f bar (%+.1f psi)",
             bar, psi, g_peakBar, g_peakPsi);
    g_app->updateModel(kModelBoost, lineBoost);

    char lineRpm[96];
    snprintf(lineRpm, sizeof(lineRpm), "RPM: %d  |  Engine Load: %d%%", rpm, load);
    g_app->updateModel(kModelRpmLoad, lineRpm);

    char lineTemps[96];
    if (hasOil) {
        snprintf(lineTemps, sizeof(lineTemps), "Oil Temp: %d C  |  Coolant: %d C", oil, coolant);
    } else {
        snprintf(lineTemps, sizeof(lineTemps), "Oil Temp: N/A  |  Coolant: %d C", coolant);
    }
    g_app->updateModel(kModelTemps, lineTemps);

    char lineIat[96];
    snprintf(lineIat, sizeof(lineIat), "Intake Air (IAT): %d C  |  Battery: %.1f V", iat, volt);
    g_app->updateModel(kModelIatVolt, lineIat);
}

void onPollTick(void*) {
    g_pollScheduled = false;
    if (!g_runApp || !g_liveEnabled) return;
    updateTelemetryOnce();
    if (g_liveEnabled && g_runApp) {
        g_pollScheduled = true;
        entrynav::hmi::postRunnable(g_runApp, g_pollRunnable, 600);
    }
}

void scheduleNextPoll() {
    if (g_runApp && g_liveEnabled && !g_pollScheduled) {
        g_pollScheduled = true;
        entrynav::hmi::postRunnable(g_runApp, g_pollRunnable, 600);
    }
}

bool onEntry(void*, const bmw::Parcel&) {
    g_liveEnabled = true;
    updateTelemetryOnce();
    scheduleNextPoll();
    return true;
}

bool onToggleLive(void*, const bmw::Parcel&) {
    g_liveEnabled = !g_liveEnabled;
    updateTelemetryOnce();
    if (g_liveEnabled) {
        scheduleNextPoll();
    }
    return true;
}

bool onRefreshNow(void*, const bmw::Parcel&) {
    updateTelemetryOnce();
    return true;
}

bool onResetPeak(void*, const bmw::Parcel&) {
    g_peakBar = 0.0;
    g_peakPsi = 0.0;
    updateTelemetryOnce();
    return true;
}

bool appOnInit(bmw::PluginApp* app) {
    g_app = app;
    g_runApp = app;
    entrynav::hmi::makeRunnable(g_pollRunnable, &onPollTick);
    entrynav::hmi::addAction(app, 2, &onEntry);
    entrynav::hmi::addAction(app, 21, &onToggleLive);
    entrynav::hmi::addAction(app, 22, &onRefreshNow);
    entrynav::hmi::addAction(app, 23, &onResetPeak);

    app->updateModel(kModelStatus, "BoostDeck Ready (Press Start / Pause Live)");
    app->updateModel(kModelBoost, "Boost: -- bar  |  Peak: -- bar");
    app->updateModel(kModelRpmLoad, "RPM: --  |  Load: --%");
    app->updateModel(kModelTemps, "Oil: -- C  |  Coolant: -- C");
    app->updateModel(kModelIatVolt, "IAT: -- C  |  Battery: -- V");
    return true;
}

void appOnError(bmw::PluginApp*, unsigned, const bmw::BasicString<char>&) {}

void appOnFinalize(bmw::PluginApp*) {
    g_liveEnabled = false;
    g_runApp = nullptr;
    g_app = nullptr;
}

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name,
                          const bmw::Bundle& params, const bmw::Bundle& config) {
    const entrynav::hmi::PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
    g_app = entrynav::hmi::newPluginApp(dispatcher, name, params, config, hooks);
    return g_app;
}

void destroyApp(void* app) {
    g_liveEnabled = false;
    g_runApp = nullptr;
    entrynav::hmi::deletePluginApp(app);
    if (app == g_app) g_app = nullptr;
}

} // namespace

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
    1, 0, "BoostDeck", "ID6EntryNav2", 1, &createApp, &destroyApp
};
}
