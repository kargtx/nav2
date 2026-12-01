#include "../common/bmw_framework.hpp"
#include "../common/diag_ipc.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

bmw::PluginApp* g_app = nullptr;

// RHMI Model IDs matching FaultCodes.xml
const unsigned kModelStatus = 40;
const unsigned kModelLine0  = 41; // 41..46 (6 DTC lines)
const int      kMaxLines    = 6;

void clearLines() {
    if (!g_app) return;
    for (int i = 0; i < kMaxLines; ++i) {
        g_app->updateModel(kModelLine0 + i, " ");
    }
}

void displayFaultResult(const std::string& ecuName, const std::string& json) {
    if (!g_app) return;
    clearLines();

    if (json.empty()) {
        g_app->updateModel(kModelStatus, "Daemon unreachable (/opt/entrynav_apps/bin/entrynav_diagd)");
        return;
    }

    if (!entrynav::ipc::jsonBool(json, "ok")) {
        std::string err = entrynav::ipc::jsonStr(json, "err");
        std::string msg = ecuName + " error: " + (err.empty() ? "No response (turn ignition ON)" : err);
        g_app->updateModel(kModelStatus, msg.c_str());
        return;
    }

    int count = entrynav::ipc::jsonInt(json, "count", 0);
    if (count == 0) {
        std::string msg = ecuName + ": 0 fault codes stored (No errors)";
        g_app->updateModel(kModelStatus, msg.c_str());
        g_app->updateModel(kModelLine0, "System OK");
        return;
    }

    char hdr[96];
    snprintf(hdr, sizeof(hdr), "%s: %d fault code(s) found", ecuName.c_str(), count);
    g_app->updateModel(kModelStatus, hdr);

    // Parse dtcs array items: {"code":"XXXXXX","active":true/false,"desc":"..."}
    size_t pos = json.find("\"dtcs\":[");
    if (pos == std::string::npos) return;
    int lineIdx = 0;
    while (lineIdx < kMaxLines) {
        size_t objStart = json.find('{', pos);
        if (objStart == std::string::npos) break;
        size_t objEnd = json.find('}', objStart);
        if (objEnd == std::string::npos) break;

        std::string item = json.substr(objStart, objEnd - objStart + 1);
        std::string code = entrynav::ipc::jsonStr(item, "code");
        std::string desc = entrynav::ipc::jsonStr(item, "desc");
        bool active = entrynav::ipc::jsonBool(item, "active");

        char line[160];
        snprintf(line, sizeof(line), "[%s] %s - %s",
                 active ? "ACTIVE" : "STORED",
                 code.c_str(),
                 desc.c_str());
        g_app->updateModel(kModelLine0 + lineIdx, line);

        ++lineIdx;
        pos = objEnd + 1;
    }
}

bool onEntry(void*, const bmw::Parcel&) {
    displayFaultResult("DME (0x12)", entrynav::ipc::sendCommand("FAULT_READ"));
    return true;
}

bool onReadDme(void*, const bmw::Parcel&) {
    if (g_app) g_app->updateModel(kModelStatus, "Reading DME (0x12) fault codes...");
    displayFaultResult("DME (0x12)", entrynav::ipc::sendCommand("FAULT_READ"));
    return true;
}

bool onReadEgs(void*, const bmw::Parcel&) {
    if (g_app) g_app->updateModel(kModelStatus, "Reading EGS Gearbox (0x18) fault codes...");
    displayFaultResult("EGS (0x18)", entrynav::ipc::sendCommand("FAULT_READ 18"));
    return true;
}

bool onClearDme(void*, const bmw::Parcel&) {
    if (!g_app) return true;
    g_app->updateModel(kModelStatus, "Clearing DME (0x12) fault codes...");
    std::string json = entrynav::ipc::sendCommand("FAULT_CLEAR");
    clearLines();
    if (entrynav::ipc::jsonBool(json, "ok")) {
        g_app->updateModel(kModelStatus, "DME fault codes cleared successfully!");
        g_app->updateModel(kModelLine0, "Press 'Read DME Faults' to verify.");
    } else {
        std::string msg = entrynav::ipc::jsonStr(json, "msg");
        g_app->updateModel(kModelStatus, ("Clear failed: " + (msg.empty() ? "Check ignition ON / engine OFF" : msg)).c_str());
    }
    return true;
}

bool appOnInit(bmw::PluginApp* app) {
    g_app = app;
    entrynav::hmi::addAction(app, 2, &onEntry);
    entrynav::hmi::addAction(app, 21, &onReadDme);
    entrynav::hmi::addAction(app, 22, &onReadEgs);
    entrynav::hmi::addAction(app, 23, &onClearDme);
    app->updateModel(kModelStatus, "Ready. Press 'Read DME Faults' (Ignition ON).");
    clearLines();
    return true;
}

void appOnError(bmw::PluginApp*, unsigned, const bmw::BasicString<char>&) {}
void appOnFinalize(bmw::PluginApp*) { g_app = nullptr; }

bmw::PluginApp* createApp(bmw::IDispatcher& dispatcher, const char* name,
                          const bmw::Bundle& params, const bmw::Bundle& config) {
    const entrynav::hmi::PluginAppHooks hooks = {&appOnInit, &appOnError, &appOnFinalize};
    g_app = entrynav::hmi::newPluginApp(dispatcher, name, params, config, hooks);
    return g_app;
}

void destroyApp(void* app) {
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
    1, 0, "Fault Codes", "ID6EntryNav2", 1, &createApp, &destroyApp
};
}
