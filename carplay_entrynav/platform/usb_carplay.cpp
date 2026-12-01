// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Apple iPhone USB CarPlay discovery, Role Switch, usbfs I/O, and udev rule management.
#include "usb_carplay.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if !defined(_WIN32)
#include <dirent.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

namespace evo {

namespace {

#if !defined(_WIN32)
bool readSysfsFile(const std::string& path, std::vector<uint8_t>& out) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t buf[1024];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < 65536) {
        out.insert(out.end(), buf, buf + n);
    }
    fclose(f);
    return true;
}

bool readSysfsUint(const std::string& path, int base, unsigned& out) {
    std::vector<uint8_t> text;
    if (!readSysfsFile(path, text) || text.empty()) return false;
    text.push_back(0);
    char* end = nullptr;
    const unsigned long v = strtoul(reinterpret_cast<const char*>(&text[0]), &end, base);
    if (end == reinterpret_cast<const char*>(&text[0])) return false;
    out = static_cast<unsigned>(v);
    return true;
}

class LinuxAppleUsbIo : public AppleUsbIo {
public:
    LinuxAppleUsbIo() : fd_(-1) {}
    ~LinuxAppleUsbIo() override { close(); }

    bool open(unsigned bus, unsigned device) {
        close();
        char path[96];
        snprintf(path, sizeof(path), "/dev/bus/usb/%03u/%03u", bus, device);
        fd_ = ::open(path, O_RDWR | O_CLOEXEC);
        return fd_ >= 0;
    }

    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    int control(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint8_t* data, uint16_t length,
                unsigned timeoutMs) override {
        usbdevfs_ctrltransfer xfer;
        memset(&xfer, 0, sizeof(xfer));
        xfer.bRequestType = type;
        xfer.bRequest = request;
        xfer.wValue = value;
        xfer.wIndex = index;
        xfer.wLength = length;
        xfer.timeout = timeoutMs;
        xfer.data = data;
        const int rc = ioctl(fd_, USBDEVFS_CONTROL, &xfer);
        return rc < 0 ? -errno : rc;
    }

    int claim(unsigned interface) override {
        const int rc = ioctl(fd_, USBDEVFS_CLAIMINTERFACE, &interface);
        return rc < 0 ? -errno : rc;
    }

    int release(unsigned interface) override {
        const int rc = ioctl(fd_, USBDEVFS_RELEASEINTERFACE, &interface);
        return rc < 0 ? -errno : rc;
    }

    int detach(unsigned interface) override {
        usbdevfs_ioctl cmd;
        memset(&cmd, 0, sizeof(cmd));
        cmd.ifno = static_cast<int>(interface);
        cmd.ioctl_code = USBDEVFS_DISCONNECT;
        const int rc = ioctl(fd_, USBDEVFS_IOCTL, &cmd);
        return rc < 0 ? -errno : rc;
    }

    int setInterface(unsigned interface, unsigned altSetting) override {
        usbdevfs_setinterface setif;
        setif.interface = interface;
        setif.altsetting = altSetting;
        const int rc = ioctl(fd_, USBDEVFS_SETINTERFACE, &setif);
        return rc < 0 ? -errno : rc;
    }

    int setConfiguration(uint8_t config) override {
        unsigned cfg = config;
        const int rc = ioctl(fd_, USBDEVFS_SETCONFIGURATION, &cfg);
        return rc < 0 ? -errno : rc;
    }

    int reset() override {
        const int rc = ioctl(fd_, USBDEVFS_RESET, nullptr);
        return rc < 0 ? -errno : rc;
    }

    int readBulkOrInterrupt(uint8_t ep, uint8_t* buf, size_t maxLen, unsigned timeoutMs) override {
        usbdevfs_bulktransfer xfer;
        memset(&xfer, 0, sizeof(xfer));
        xfer.ep = ep;
        xfer.len = static_cast<unsigned>(maxLen);
        xfer.timeout = timeoutMs;
        xfer.data = buf;
        const int rc = ioctl(fd_, USBDEVFS_BULK, &xfer);
        return rc < 0 ? -errno : rc;
    }

    int writeBulkOrInterrupt(uint8_t ep, const uint8_t* data, size_t len, unsigned timeoutMs) override {
        usbdevfs_bulktransfer xfer;
        memset(&xfer, 0, sizeof(xfer));
        xfer.ep = ep;
        xfer.len = static_cast<unsigned>(len);
        xfer.timeout = timeoutMs;
        xfer.data = const_cast<uint8_t*>(data);
        const int rc = ioctl(fd_, USBDEVFS_BULK, &xfer);
        return rc < 0 ? -errno : rc;
    }

private:
    int fd_;
};
#endif

}  // namespace

std::vector<AppleUsbDevice> listAppleUsbDevices(const char* sysfsRoot) {
    std::vector<AppleUsbDevice> out;
#if defined(_WIN32)
    (void)sysfsRoot;
    return out;
#else
    DIR* dir = opendir(sysfsRoot);
    if (!dir) return out;
    while (dirent* ent = readdir(dir)) {
        const std::string name = ent->d_name;
        if (name.empty() || name[0] < '0' || name[0] > '9' || name.find(':') != std::string::npos ||
            name.find('-') == std::string::npos) {
            continue;
        }
        const std::string base = std::string(sysfsRoot) + "/" + name;
        unsigned vendor = 0, product = 0, bus = 0, dev = 0, cfg = 0;
        std::vector<uint8_t> desc;
        if (!readSysfsUint(base + "/idVendor", 16, vendor) || !readSysfsUint(base + "/idProduct", 16, product) ||
            !readSysfsUint(base + "/busnum", 10, bus) || !readSysfsUint(base + "/devnum", 10, dev) ||
            !readSysfsFile(base + "/descriptors", desc)) {
            continue;
        }
        readSysfsUint(base + "/bConfigurationValue", 10, cfg);
        if (vendor != cp::kAppleVendorId) {
            continue;
        }
        AppleUsbDevice info;
        info.name = name;
        info.vendor = static_cast<uint16_t>(vendor);
        info.product = static_cast<uint16_t>(product);
        info.bus = bus;
        info.device = dev;
        info.currentConfig = static_cast<uint8_t>(cfg);
        info.descriptors = desc;
        out.push_back(info);
    }
    closedir(dir);
    return out;
#endif
}

std::vector<AppleUsbDevice> LinuxUsbCarPlayBus::list() {
    return listAppleUsbDevices();
}

AppleUsbIo* LinuxUsbCarPlayBus::open(const AppleUsbDevice& dev) {
#if defined(_WIN32)
    (void)dev;
    return nullptr;
#else
    LinuxAppleUsbIo* io = new LinuxAppleUsbIo();
    if (!io->open(dev.bus, dev.device)) {
        delete io;
        return nullptr;
    }
    return io;
#endif
}

bool LinuxUsbCarPlayBus::interfaceUp(const std::string& ifName) {
#if defined(_WIN32)
    (void)ifName;
    return false;
#else
    return if_nametoindex(ifName.c_str()) != 0;
#endif
}

void LinuxUsbCarPlayBus::protect(const AppleUsbDevice& dev) {
#if defined(_WIN32)
    (void)dev;
#else
    char path[64];
    snprintf(path, sizeof(path), "/dev/bus/usb/%03u/%03u", dev.bus, dev.device);
    chmod(path, 0600);
#endif
}

uint32_t LinuxUsbCarPlayBus::nowMs() {
#if defined(_WIN32)
    return 0;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint32_t>(ts.tv_sec) * 1000u + static_cast<uint32_t>(ts.tv_nsec / 1000000);
#endif
}

void LinuxUsbCarPlayBus::sleepMs(unsigned ms) {
#if defined(_WIN32)
    (void)ms;
#else
    usleep(ms * 1000u);
#endif
}

const char kCpUdevRuleDir[] = "/run/udev/rules.d";
const char kCpUdevRuleName[] = "99-zz-cp-entrynav-usb.rules";
const char kCpUdevRule[] =
    "# cp-entrynav: keep Apple devices (05ac) root-only while wired CarPlay runs, in memory (/run).\n"
    "ACTION!=\"add\", GOTO=\"cp_entrynav_usb_end\"\n"
    "SUBSYSTEM!=\"usb\", GOTO=\"cp_entrynav_usb_end\"\n"
    "ENV{DEVTYPE}!=\"usb_device\", GOTO=\"cp_entrynav_usb_end\"\n"
    "ATTR{idVendor}==\"05ac\", GROUP:=\"root\", MODE:=\"0600\"\n"
    "LABEL=\"cp_entrynav_usb_end\"\n";

bool installCpUdevRule(const char* dir, std::string& error) {
#if defined(_WIN32)
    (void)dir;
    error = "udev unavailable on Windows";
    return false;
#else
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        error = std::string(dir) + ": " + strerror(errno);
        return false;
    }
    const std::string path = std::string(dir) + "/" + kCpUdevRuleName;
    const std::string tmp = std::string(dir) + "/.cp-entrynav-usb.tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) {
        error = tmp + ": " + strerror(errno);
        return false;
    }
    const size_t len = strlen(kCpUdevRule);
    const bool ok = fwrite(kCpUdevRule, 1, len, f) == len && fclose(f) == 0 && chmod(tmp.c_str(), 0644) == 0 &&
                    rename(tmp.c_str(), path.c_str()) == 0;
    if (!ok) {
        error = path + ": " + strerror(errno);
        unlink(tmp.c_str());
        return false;
    }
    return true;
#endif
}

void removeCpUdevRule(const char* dir) {
#if defined(_WIN32)
    (void)dir;
#else
    unlink((std::string(dir) + "/" + kCpUdevRuleName).c_str());
#endif
}

UsbCarPlayLink::UsbCarPlayLink(UsbCarPlayBus& bus, LogFn log, void* user)
    : bus_(bus), log_(log), user_(user), io_(nullptr), claimedIf_(-1), lastSwitchMs_(0) {}

UsbCarPlayLink::~UsbCarPlayLink() {
    close();
}

void UsbCarPlayLink::say(const char* fmt, ...) {
    if (!log_) return;
    char line[320];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    log_(line, user_);
}

void UsbCarPlayLink::close() {
    if (io_) {
        if (claimedIf_ >= 0) {
            io_->release(static_cast<unsigned>(claimedIf_));
            claimedIf_ = -1;
        }
        delete io_;
        io_ = nullptr;
    }
}

bool UsbCarPlayLink::iphonePresent(AppleUsbDevice* out) {
    const std::vector<AppleUsbDevice> devs = bus_.list();
    for (size_t i = 0; i < devs.size(); ++i) {
        if (devs[i].vendor == cp::kAppleVendorId) {
            if (out) *out = devs[i];
            return true;
        }
    }
    return false;
}

bool UsbCarPlayLink::connect(cp::UsbIap2Endpoints& outEps, bool issueRoleSwitch, bool* outRoleSwitchSent) {
    if (outRoleSwitchSent) *outRoleSwitchSent = false;
    close();
    AppleUsbDevice dev;
    if (!iphonePresent(&dev)) {
        return false;
    }
    bus_.protect(dev);
    cp::UsbIap2Endpoints eps;
    const bool parsed = cp::parseAppleCarPlayDescriptors(
        dev.descriptors.empty() ? nullptr : &dev.descriptors[0], dev.descriptors.size(), eps);

    AppleUsbIo* io = bus_.open(dev);
    if (!io) {
        say("%s: unable to open Apple USB device (%04x:%04x)", dev.name.c_str(), dev.vendor, dev.product);
        return false;
    }

    if (issueRoleSwitch && !eps.hasNcm) {
        const uint32_t now = bus_.nowMs();
        if (switchedPort_ != dev.name || now - lastSwitchMs_ > 5000) {
            say("%s: sending Apple CarPlay USB Role Switch (0x40/0x51)", dev.name.c_str());
            const int rc = io->control(cp::kAppleRoleSwitchRequestType, cp::kAppleRoleSwitchRequest,
                                       cp::kAppleRoleSwitchValue, cp::kAppleRoleSwitchIndex, nullptr, 0, 1000);
            switchedPort_ = dev.name;
            lastSwitchMs_ = now;
            if (rc >= 0) {
                if (outRoleSwitchSent) *outRoleSwitchSent = true;
                delete io;
                bus_.sleepMs(500);
                return false;  // caller polls again or enters USB Gadget host-wait
            }
        }
    }

    if (!parsed || !eps.valid) {
        delete io;
        say("%s: Apple device %04x:%04x cfg=%u has no CarPlay iAP2 interface yet (desc=%uB, ncm=%s)",
            dev.name.c_str(), dev.vendor, dev.product, dev.currentConfig,
            static_cast<unsigned>(dev.descriptors.size()), eps.hasNcm ? "yes" : "no");
        return false;
    }

    if (eps.configuration != 0 && dev.currentConfig != eps.configuration) {
        say("%s: switching USB configuration %u -> %u", dev.name.c_str(), dev.currentConfig, eps.configuration);
        const int cfgRc = io->setConfiguration(eps.configuration);
        if (cfgRc < 0) {
            say("%s: USBDEVFS_SETCONFIGURATION(%u) warning: %d", dev.name.c_str(), eps.configuration, cfgRc);
        }
    }

    io->detach(eps.interfaceNumber);
    if (io->claim(eps.interfaceNumber) < 0) {
        delete io;
        say("%s: failed to claim iAP2 interface %u", dev.name.c_str(), eps.interfaceNumber);
        return false;
    }

    io_ = io;
    claimedIf_ = static_cast<int>(eps.interfaceNumber);
    outEps = eps;
    say("%s: claimed CarPlay iAP2 interface %u (ep in=0x%02x out=0x%02x, ncm=%s)", dev.name.c_str(),
        eps.interfaceNumber, eps.inEndpoint, eps.outEndpoint, eps.hasNcm ? "yes" : "no");
    return true;
}

}  // namespace evo
