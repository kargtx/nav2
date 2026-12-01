// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// USB OTG Gadget bring-up (configfs + FunctionFS iAP2 + NCM) for EntryNav2.
#include "usb_gadget_carplay.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <vector>

#include "evo_log.hpp"
#include "evo_process.hpp"

namespace evo {

namespace {

#ifndef USB_DIR_OUT
#define USB_DIR_OUT 0
#endif
#ifndef USB_DIR_IN
#define USB_DIR_IN 0x80
#endif

// FunctionFS v2 descriptor structures (explicitly defined so older 3.12 headers work cleanly)
struct FfsDescsHeadV2 {
    uint32_t magic;
    uint32_t length;
    uint32_t flags;
} __attribute__((packed));

struct FfsEndpointDescNoAudio {
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint8_t bEndpointAddress;
    uint8_t bmAttributes;
    uint16_t wMaxPacketSize;
    uint8_t bInterval;
} __attribute__((packed));

struct FfsStringsHead {
    uint32_t magic;
    uint32_t length;
    uint32_t str_count;
    uint32_t lang_count;
} __attribute__((packed));

const uint32_t kFfsDescsMagicV2 = 3;
const uint32_t kFfsHasFsDesc = 1;
const uint32_t kFfsHasHsDesc = 2;
const uint32_t kFfsStringsMagic = 2;

struct Iap2FfsDescs {
    FfsDescsHeadV2 header;
    uint32_t fs_count;
    uint32_t hs_count;
    struct {
        struct usb_interface_descriptor intf;
        FfsEndpointDescNoAudio o, i;
    } __attribute__((packed)) fs, hs;
} __attribute__((packed));

const char kFfsIap2Str[] = "iAP2 Interface";

struct Iap2FfsStrings {
    FfsStringsHead header;
    uint16_t lang;
    char str[sizeof(kFfsIap2Str)];
} __attribute__((packed));

bool writeTextFile(const std::string& path, const std::string& val) {
    const int fd = open(path.c_str(), O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t wr = write(fd, val.data(), val.size());
    close(fd);
    return wr == static_cast<ssize_t>(val.size());
}

void ensureDir(const std::string& path) {
    mkdir(path.c_str(), 0755);
}

void loadModuleIfPresent(const std::string& relPath) {
    struct utsname u;
    if (uname(&u) != 0) return;
    const std::string full = std::string("/lib/modules/") + u.release + "/kernel/" + relPath;
    if (access(full.c_str(), F_OK) == 0) {
        std::string out;
        std::vector<std::string> args;
        args.push_back(full);
        runCommand("/sbin/insmod", args, out, 3000);
    }
}

std::string findFirstDirEntry(const std::string& dirPath) {
    DIR* d = opendir(dirPath.c_str());
    if (!d) return "";
    std::string res;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        res = e->d_name;
        break;
    }
    closedir(d);
    return res;
}

void switchOtgToDevice() {
    // 1. Try /sys/class/usb_role/*/role
    const std::string roleEntry = findFirstDirEntry("/sys/class/usb_role");
    if (!roleEntry.empty()) {
        writeTextFile("/sys/class/usb_role/" + roleEntry + "/role", "device");
    }
    // 2. Try DRA72x dwc3 debugfs mode (48890000.usb): 3.12 dwc3 expects "peripheral"
    if (access("/sys/kernel/debug/48890000.usb/mode", F_OK) == 0) {
        if (!writeTextFile("/sys/kernel/debug/48890000.usb/mode", "peripheral")) {
            writeTextFile("/sys/kernel/debug/48890000.usb/mode", "device");
        }
    }
}

std::string detectNcmInterface() {
    const char* candidates[] = {"usb0", "usb1"};
    for (int i = 0; i < 2; ++i) {
        if (if_nametoindex(candidates[i]) != 0) return candidates[i];
    }
    return "usb0";
}

void bringUpNcmInterface(const std::string& ifName) {
    if (if_nametoindex(ifName.c_str()) == 0) return;
    writeTextFile("/proc/sys/net/ipv6/conf/" + ifName + "/disable_ipv6", "0\n");

    const int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());

    struct sockaddr_in* addr = reinterpret_cast<struct sockaddr_in*>(&ifr.ifr_addr);
    addr->sin_family = AF_INET;
    inet_pton(AF_INET, "169.254.20.15", &addr->sin_addr);
    ioctl(sock, SIOCSIFADDR, &ifr);
    inet_pton(AF_INET, "255.255.0.0", &addr->sin_addr);
    ioctl(sock, SIOCSIFNETMASK, &ifr);

    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());
    if (ioctl(sock, SIOCGIFFLAGS, &ifr) == 0) {
        ifr.ifr_flags |= (IFF_UP | IFF_RUNNING);
        ioctl(sock, SIOCSIFFLAGS, &ifr);
    }
    close(sock);
}

}  // namespace

UsbGadgetCarPlay::UsbGadgetCarPlay() : ep0_(-1), ep1_(-1), ep2_(-1), netIf_("usb0") {}

UsbGadgetCarPlay::~UsbGadgetCarPlay() {
    stop();
}

bool UsbGadgetCarPlay::start(unsigned waitHostMs) {
    stop();

    loadModuleIfPresent("fs/configfs/configfs.ko");
    loadModuleIfPresent("drivers/usb/gadget/libcomposite.ko");
    loadModuleIfPresent("drivers/usb/gadget/u_ether.ko");
    loadModuleIfPresent("drivers/usb/gadget/usb_f_ncm.ko");
    loadModuleIfPresent("drivers/usb/gadget/u_rndis.ko");
    loadModuleIfPresent("drivers/usb/gadget/g_ffs.ko");

    switchOtgToDevice();
    udcName_ = findFirstDirEntry("/sys/class/udc");
    if (udcName_.empty()) {
        ELOG("UsbGadget", "no /sys/class/udc found (OTG gadget controller unavailable)");
        return false;
    }

    ensureDir("/sys/kernel/config");
    mount("none", "/sys/kernel/config", "configfs", 0, nullptr);

    const std::string g = "/sys/kernel/config/usb_gadget/carplay";
    ensureDir(g);
    writeTextFile(g + "/idVendor", "0x08e4");
    writeTextFile(g + "/idProduct", "0x01c0");
    writeTextFile(g + "/bDeviceClass", "0xef");
    writeTextFile(g + "/bDeviceSubClass", "0x02");
    writeTextFile(g + "/bDeviceProtocol", "0x01");
    writeTextFile(g + "/bcdUSB", "0x0200");

    ensureDir(g + "/strings");
    ensureDir(g + "/strings/0x409");
    writeTextFile(g + "/strings/0x409/serialnumber", "000081500001343C2EC0401C");
    writeTextFile(g + "/strings/0x409/manufacturer", "BMW EntryNav2");
    writeTextFile(g + "/strings/0x409/product", "CarPlay");

    ensureDir(g + "/configs");
    ensureDir(g + "/configs/c.1");
    ensureDir(g + "/configs/c.1/strings");
    ensureDir(g + "/configs/c.1/strings/0x409");
    writeTextFile(g + "/configs/c.1/strings/0x409/configuration", "CarPlay");
    writeTextFile(g + "/configs/c.1/MaxPower", "500");

    ensureDir(g + "/functions");
    ensureDir(g + "/functions/ffs.iap2");
    ensureDir(g + "/functions/ncm.0");
    symlink((g + "/functions/ffs.iap2").c_str(), (g + "/configs/c.1/ffs.iap2").c_str());
    symlink((g + "/functions/ncm.0").c_str(), (g + "/configs/c.1/ncm.0").c_str());

    ensureDir("/dev/ffs-iap2");
    if (mount("iap2", "/dev/ffs-iap2", "functionfs", 0, nullptr) != 0 && errno != EBUSY) {
        ELOG("UsbGadget", "mount functionfs failed: %s", strerror(errno));
        stop();
        return false;
    }

    ep0_ = open("/dev/ffs-iap2/ep0", O_RDWR | O_CLOEXEC);
    if (ep0_ < 0) {
        ELOG("UsbGadget", "open /dev/ffs-iap2/ep0 failed: %s", strerror(errno));
        stop();
        return false;
    }

    Iap2FfsDescs descs;
    memset(&descs, 0, sizeof(descs));
    descs.header.magic = htole32(kFfsDescsMagicV2);
    descs.header.length = htole32(sizeof(descs));
    descs.header.flags = htole32(kFfsHasFsDesc | kFfsHasHsDesc);
    descs.fs_count = htole32(3);
    descs.hs_count = htole32(3);

    descs.fs.intf.bLength = sizeof(struct usb_interface_descriptor);
    descs.fs.intf.bDescriptorType = USB_DT_INTERFACE;
    descs.fs.intf.bNumEndpoints = 2;
    descs.fs.intf.bInterfaceClass = 0xFF;
    descs.fs.intf.bInterfaceSubClass = 0xF0;
    descs.fs.intf.bInterfaceProtocol = 0x00;
    descs.fs.intf.iInterface = 1;
    descs.fs.o.bLength = USB_DT_ENDPOINT_SIZE;
    descs.fs.o.bDescriptorType = USB_DT_ENDPOINT;
    descs.fs.o.bEndpointAddress = 1 | USB_DIR_OUT;
    descs.fs.o.bmAttributes = USB_ENDPOINT_XFER_BULK;
    descs.fs.o.wMaxPacketSize = htole16(64);
    descs.fs.i.bLength = USB_DT_ENDPOINT_SIZE;
    descs.fs.i.bDescriptorType = USB_DT_ENDPOINT;
    descs.fs.i.bEndpointAddress = 2 | USB_DIR_IN;
    descs.fs.i.bmAttributes = USB_ENDPOINT_XFER_BULK;
    descs.fs.i.wMaxPacketSize = htole16(64);

    descs.hs = descs.fs;
    descs.hs.o.wMaxPacketSize = htole16(512);
    descs.hs.i.wMaxPacketSize = htole16(512);

    Iap2FfsStrings strs;
    memset(&strs, 0, sizeof(strs));
    strs.header.magic = htole32(kFfsStringsMagic);
    strs.header.length = htole32(sizeof(strs));
    strs.header.str_count = htole32(1);
    strs.header.lang_count = htole32(1);
    strs.lang = htole16(0x0409);
    memcpy(strs.str, kFfsIap2Str, sizeof(kFfsIap2Str));

    if (write(ep0_, &descs, sizeof(descs)) < 0 || write(ep0_, &strs, sizeof(strs)) < 0) {
        ELOG("UsbGadget", "write ffs descriptors failed: %s", strerror(errno));
        stop();
        return false;
    }

    if (!writeTextFile(g + "/UDC", udcName_)) {
        ELOG("UsbGadget", "bind UDC %s failed", udcName_.c_str());
        stop();
        return false;
    }
    ELOG("UsbGadget", "gadget bound to UDC %s, waiting for iPhone host...", udcName_.c_str());

    const unsigned iters = waitHostMs / 200;
    for (unsigned t = 0; t < iters; ++t) {
        ep1_ = open("/dev/ffs-iap2/ep1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        ep2_ = open("/dev/ffs-iap2/ep2", O_WRONLY | O_CLOEXEC);
        if (ep1_ >= 0 && ep2_ >= 0) break;
        if (ep1_ >= 0) {
            close(ep1_);
            ep1_ = -1;
        }
        if (ep2_ >= 0) {
            close(ep2_);
            ep2_ = -1;
        }
        usleep(200000);
    }

    if (ep1_ < 0 || ep2_ < 0) {
        ELOG("UsbGadget", "iPhone host did not open FunctionFS endpoints within %ums", waitHostMs);
        stop();
        return false;
    }

    netIf_ = detectNcmInterface();
    bringUpNcmInterface(netIf_);
    ELOG("UsbGadget", "iPhone is hosting us! ep1/ep2 open, NCM interface %s up", netIf_.c_str());
    return true;
}

void UsbGadgetCarPlay::stop() {
    if (ep1_ >= 0) {
        close(ep1_);
        ep1_ = -1;
    }
    if (ep2_ >= 0) {
        close(ep2_);
        ep2_ = -1;
    }
    if (ep0_ >= 0) {
        close(ep0_);
        ep0_ = -1;
    }
    writeTextFile("/sys/kernel/config/usb_gadget/carplay/UDC", "\n");
    umount("/dev/ffs-iap2");
}

int UsbGadgetCarPlay::readIap2(uint8_t* buf, size_t maxLen, unsigned timeoutMs) {
    if (ep1_ < 0) return -ENODEV;
    struct pollfd pfd;
    pfd.fd = ep1_;
    pfd.events = POLLIN;
    pfd.revents = 0;
    const int pr = poll(&pfd, 1, static_cast<int>(timeoutMs));
    if (pr == 0) return -ETIMEDOUT;
    if (pr < 0) return -errno;
    const ssize_t n = read(ep1_, buf, maxLen);
    return n < 0 ? -errno : static_cast<int>(n);
}

int UsbGadgetCarPlay::writeIap2(const uint8_t* data, size_t len) {
    if (ep2_ < 0) return -ENODEV;
    const ssize_t n = write(ep2_, data, len);
    return n < 0 ? -errno : static_cast<int>(n);
}

}  // namespace evo
