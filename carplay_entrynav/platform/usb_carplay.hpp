// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iPhone USB CarPlay discovery, Role Switch, NCM/iAP2 usbfs link, and udev protection.
#ifndef CP_ENTRYNAV_PLATFORM_USB_CARPLAY_HPP
#define CP_ENTRYNAV_PLATFORM_USB_CARPLAY_HPP

#include <stdint.h>

#include <string>
#include <vector>

#include "cp_usb_protocol.hpp"

namespace evo {

struct AppleUsbDevice {
    std::string name;  // sysfs port name e.g. "1-1"
    uint16_t vendor;
    uint16_t product;
    unsigned bus;
    unsigned device;
    uint8_t currentConfig;
    std::vector<uint8_t> descriptors;
    AppleUsbDevice() : vendor(0), product(0), bus(0), device(0), currentConfig(0) {}
};

class AppleUsbIo {
public:
    virtual ~AppleUsbIo() {}
    virtual int control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t* data, uint16_t length,
                        unsigned timeoutMs) = 0;
    virtual int claim(unsigned interface) = 0;
    virtual int release(unsigned interface) = 0;
    virtual int detach(unsigned interface) = 0;
    virtual int setInterface(unsigned interface, unsigned altSetting) = 0;
    virtual int setConfiguration(uint8_t config) = 0;
    virtual int reset() = 0;
    virtual int readBulkOrInterrupt(uint8_t ep, uint8_t* buf, size_t maxLen, unsigned timeoutMs) = 0;
    virtual int writeBulkOrInterrupt(uint8_t ep, const uint8_t* data, size_t len, unsigned timeoutMs) = 0;
};

class UsbCarPlayBus {
public:
    virtual ~UsbCarPlayBus() {}
    virtual std::vector<AppleUsbDevice> list() = 0;
    virtual AppleUsbIo* open(const AppleUsbDevice& dev) = 0;
    virtual bool interfaceUp(const std::string& ifName) = 0;
    virtual void protect(const AppleUsbDevice& dev) = 0;
    virtual uint32_t nowMs() = 0;
    virtual void sleepMs(unsigned ms) = 0;
};

class LinuxUsbCarPlayBus : public UsbCarPlayBus {
public:
    std::vector<AppleUsbDevice> list() override;
    AppleUsbIo* open(const AppleUsbDevice& dev) override;
    bool interfaceUp(const std::string& ifName) override;
    void protect(const AppleUsbDevice& dev) override;
    uint32_t nowMs() override;
    void sleepMs(unsigned ms) override;
};

// Reads Apple USB devices from sysfs (/sys/bus/usb/devices by default).
std::vector<AppleUsbDevice> listAppleUsbDevices(const char* sysfsRoot = "/sys/bus/usb/devices");

// Udev rule keeping BMW's vmostAuxInUSB / AuxInUCM away from Apple devices (0x05AC) while cp-entrynav owns them.
extern const char kCpUdevRuleDir[];
extern const char kCpUdevRuleName[];
extern const char kCpUdevRule[];
bool installCpUdevRule(const char* dir, std::string& error);
void removeCpUdevRule(const char* dir);

// Manages finding an iPhone on USB, issuing Apple Role Switch if needed, and claiming the iAP2 interface.
class UsbCarPlayLink {
public:
    typedef void (*LogFn)(const char* line, void* user);

    UsbCarPlayLink(UsbCarPlayBus& bus, LogFn log = nullptr, void* user = nullptr);
    ~UsbCarPlayLink();

    // True when an Apple device (0x05AC) is currently present on the bus.
    bool iphonePresent(AppleUsbDevice* out = nullptr);

    // Attempts to prepare iAP2 + NCM on the attached iPhone.
    // Returns true with opened AppleUsbIo* (owned by UsbCarPlayLink until close()) and endpoint info.
    bool connect(cp::UsbIap2Endpoints& outEps, bool issueRoleSwitch = true, bool* outRoleSwitchSent = nullptr);
    void close();

    AppleUsbIo* io() const { return io_; }
    bool ncmReady() const { return bus_.interfaceUp("usb0"); }

private:
    void say(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

    UsbCarPlayBus& bus_;
    LogFn log_;
    void* user_;
    AppleUsbIo* io_;
    int claimedIf_;
    uint32_t lastSwitchMs_;
    std::string switchedPort_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_USB_CARPLAY_HPP
