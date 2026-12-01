#ifndef ENTRYNAV_BMW_FRAMEWORK_HPP
#define ENTRYNAV_BMW_FRAMEWORK_HPP

#include <stddef.h>
#include <stdint.h>

namespace bmw {
class IDispatcher;
class Bundle;
class Runnable;
enum RHMIInterfaceVersion { RHMI_INTERFACE_VERSION_1 = 1 };

template <typename T>
class BasicString {
public:
    BasicString(const T* s);
    BasicString(const BasicString& other);
    ~BasicString();
    const T* raw() const { return m_data; }
private:
    T* m_data;
};

class Parcel {
public:
    explicit Parcel(bool value);
    ~Parcel();
    void readBool(bool& value) const;
private:
    unsigned char m_storage[32];
};

class TextID {
public:
    explicit TextID(unsigned id);
private:
    unsigned m_id, m_type;
};

class ImageID {
public:
    explicit ImageID(unsigned id);
private:
    unsigned m_id, m_type;
};

template <typename R, typename A1, typename A2, typename A3, typename A4>
struct Delegate {
    void* object;
    R (*stub)(void* object, A1 a1);
};
using ActionDelegate = Delegate<bool, const Parcel&, void, void, void>;

const size_t kPluginAppStorage = 0x200;
class PluginApp {
public:
    PluginApp(IDispatcher& dispatcher, BasicString<char> name, unsigned major, unsigned minor,
              RHMIInterfaceVersion rhmi, const Bundle& params, const Bundle& config);
    void addHandler(unsigned actionId, const ActionDelegate& handler);
    void addHandler(unsigned id, unsigned type, const ActionDelegate& handler);
    void triggerEvent(unsigned eventId);
    void post(Runnable* runnable, unsigned delayMs);
    void updateModel(unsigned modelId, const TextID& text);
    void updateModel(unsigned modelId, const ImageID& image);
    void updateModel(unsigned modelId, bool value);
    void updateModel(unsigned modelId, const char* text);
private:
    unsigned char m_storage[kPluginAppStorage];
};
} // namespace bmw

namespace entrynav {
namespace hmi {

struct AppRunnable {
    void** vptr;
    void* vtbl[5];
};

void makeRunnable(AppRunnable& r, void (*run)(void*));
void postRunnable(bmw::PluginApp* app, AppRunnable& r, unsigned delayMs);

typedef bool (*ActionStub)(void* app, const bmw::Parcel& value);
void addAction(bmw::PluginApp* app, unsigned actionId, ActionStub stub);

struct PluginAppHooks {
    bool (*onInit)(bmw::PluginApp* app);
    void (*onError)(bmw::PluginApp* app, unsigned code, const bmw::BasicString<char>& text);
    void (*onFinalize)(bmw::PluginApp* app);
};

bmw::PluginApp* newPluginApp(bmw::IDispatcher& dispatcher, const char* name, const bmw::Bundle& params,
                             const bmw::Bundle& config, const PluginAppHooks& hooks);
void deletePluginApp(void* app);

} // namespace hmi
} // namespace entrynav

#endif
