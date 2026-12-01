#include "bmw_framework.hpp"

#include <dlfcn.h>
#include <new>
#include <string.h>

namespace entrynav {
namespace hmi {

namespace {
enum { kSlotOnError = 21, kSlotOnInit = 22, kSlotOnFinalize = 23, kVtblSlots = 34 };
void* g_vtbl[2 + kVtblSlots];

void runnableNoop(void*) {}
} // namespace

void makeRunnable(AppRunnable& r, void (*run)(void*)) {
    void** vtbl = r.vtbl;
    void** base = reinterpret_cast<void**>(dlsym(RTLD_DEFAULT, "_ZTVN3bmw8RunnableE"));
    if (base) {
        memcpy(vtbl, base, 5 * sizeof(void*));
    } else {
        vtbl[0] = nullptr;
        vtbl[1] = nullptr;
    }
    vtbl[2] = reinterpret_cast<void*>(&runnableNoop);
    vtbl[3] = reinterpret_cast<void*>(&runnableNoop);
    vtbl[4] = reinterpret_cast<void*>(run);
    r.vptr = vtbl + 2;
}

void postRunnable(bmw::PluginApp* app, AppRunnable& r, unsigned delayMs) {
    if (app) {
        app->post(reinterpret_cast<bmw::Runnable*>(&r), delayMs);
    }
}

void addAction(bmw::PluginApp* app, unsigned actionId, ActionStub stub) {
    bmw::ActionDelegate d;
    d.object = app;
    d.stub = stub;
    app->addHandler(actionId, d);
}

bmw::PluginApp* newPluginApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                             const bmw::Bundle& config, const PluginAppHooks& hooks) {
    void* mem = ::operator new(bmw::kPluginAppStorage);
    memset(mem, 0, bmw::kPluginAppStorage);
    bmw::PluginApp* app = new (mem) bmw::PluginApp(
        dispatcher, bmw::BasicString<char>(name ? name : "EntryNavApp"), 1, 0,
        bmw::RHMI_INTERFACE_VERSION_1, params, config);

    void** base = *reinterpret_cast<void***>(app);
    memcpy(g_vtbl, base - 2, sizeof(g_vtbl));
    g_vtbl[2 + kSlotOnInit] = reinterpret_cast<void*>(hooks.onInit);
    g_vtbl[2 + kSlotOnError] = reinterpret_cast<void*>(hooks.onError);
    g_vtbl[2 + kSlotOnFinalize] = reinterpret_cast<void*>(hooks.onFinalize);
    *reinterpret_cast<void***>(app) = g_vtbl + 2;
    return app;
}

void deletePluginApp(void* app) {
    if (!app) return;
    void** vt = *reinterpret_cast<void***>(app);
    reinterpret_cast<void (*)(void*)>(vt[1])(app);
}

} // namespace hmi
} // namespace entrynav
