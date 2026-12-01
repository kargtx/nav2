// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Userspace CDC-NCM (NTB16) over usbfs <-> Linux TAP (/dev/net/tun) bridge.
#include "usb_ncm_tap.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/if_tun.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <vector>

#include "cp_ncm.hpp"
#include "evo_log.hpp"
#include "evo_process.hpp"

namespace evo {

namespace {

int openTapDevice(std::string& ifName) {
    int fd = open("/dev/net/tun", O_RDWR | O_CLOEXEC);
    if (fd < 0 && (errno == ENOENT || errno == ENODEV)) {
        struct utsname u;
        std::string cmdOut;
        std::vector<std::string> args;
        if (uname(&u) == 0) {
            char modPath[256];
            snprintf(modPath, sizeof(modPath), "/lib/modules/%s/kernel/drivers/net/tun.ko", u.release);
            args.push_back(modPath);
            runCommand("/sbin/insmod", args, cmdOut, 3000);
        } else {
            args.push_back("tun");
            runCommand("/sbin/modprobe", args, cmdOut, 3000);
        }
        fd = open("/dev/net/tun", O_RDWR | O_CLOEXEC);
    }
    if (fd < 0) return -1;

    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    ifr.ifr_flags = IFF_TAP | IFF_NO_PI;
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) {
        close(fd);
        return -1;
    }
    ifName = ifr.ifr_name;
    return fd;
}

bool configureTapInterface(const std::string& ifName) {
    const int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return false;

    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());

    // Set deterministic local MAC address (02:43:50:4E:56:01)
    if (ioctl(sock, SIOCGIFHWADDR, &ifr) == 0) {
        ifr.ifr_hwaddr.sa_data[0] = 0x02;
        ifr.ifr_hwaddr.sa_data[1] = 0x43;
        ifr.ifr_hwaddr.sa_data[2] = 0x50;
        ifr.ifr_hwaddr.sa_data[3] = 0x4E;
        ifr.ifr_hwaddr.sa_data[4] = 0x56;
        ifr.ifr_hwaddr.sa_data[5] = 0x01;
        ioctl(sock, SIOCSIFHWADDR, &ifr);
    }

    // Assign link-local IPv4 169.254.20.15/16
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());
    struct sockaddr_in* addr = reinterpret_cast<struct sockaddr_in*>(&ifr.ifr_addr);
    addr->sin_family = AF_INET;
    inet_pton(AF_INET, "169.254.20.15", &addr->sin_addr);
    ioctl(sock, SIOCSIFADDR, &ifr);

    inet_pton(AF_INET, "255.255.0.0", &addr->sin_addr);
    ioctl(sock, SIOCSIFNETMASK, &ifr);

    // Enable IPv6 link-local (fe80::) if procfs knob exists
    char procPath[128];
    snprintf(procPath, sizeof(procPath), "/proc/sys/net/ipv6/conf/%s/disable_ipv6", ifName.c_str());
    const int pfd = open(procPath, O_WRONLY | O_CLOEXEC);
    if (pfd >= 0) {
        const ssize_t wr = write(pfd, "0\n", 2);
        (void)wr;
        close(pfd);
    }

    // Bring interface UP
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifName.c_str());
    if (ioctl(sock, SIOCGIFFLAGS, &ifr) == 0) {
        ifr.ifr_flags |= (IFF_UP | IFF_RUNNING | IFF_MULTICAST);
        ioctl(sock, SIOCSIFFLAGS, &ifr);
    }
    close(sock);
    return true;
}

void setTapFirewallRules(const std::string& ifName, bool add) {
    const char* action = add ? "-A" : "-D";
    const char* tools[2] = {"/usr/sbin/iptables", "/usr/sbin/ip6tables"};
    const char* dirs[2][2] = {{"INPUT", "-i"}, {"OUTPUT", "-o"}};
    std::string out;
    for (int t = 0; t < 2; ++t) {
        for (int d = 0; d < 2; ++d) {
            if (add) {
                std::vector<std::string> chk;
                chk.push_back("-C");
                chk.push_back(dirs[d][0]);
                chk.push_back(dirs[d][1]);
                chk.push_back(ifName);
                chk.push_back("-j");
                chk.push_back("ACCEPT");
                if (runCommand(tools[t], chk, out, 1000) == 0) continue;
            }
            std::vector<std::string> args;
            args.push_back(action);
            args.push_back(dirs[d][0]);
            args.push_back(dirs[d][1]);
            args.push_back(ifName);
            args.push_back("-j");
            args.push_back("ACCEPT");
            runCommand(tools[t], args, out, 1000);
        }
    }
}

}  // namespace

UsbNcmTapBridge::UsbNcmTapBridge()
    : io_(nullptr), tapFd_(-1), running_(false), usbRxStarted_(false), tapRxStarted_(false), txSeq_(0) {}

UsbNcmTapBridge::~UsbNcmTapBridge() {
    stop();
}

bool UsbNcmTapBridge::start(AppleUsbIo* io, const cp::UsbIap2Endpoints& eps, const std::string& ifName) {
    stop();
    if (!io || !eps.hasNcm || !eps.ncmInEp || !eps.ncmOutEp) return false;

    io_ = io;
    eps_ = eps;
    ifName_ = ifName;

    io_->detach(eps_.ncmCommIf);
    io_->detach(eps_.ncmDataIf);
    if (io_->claim(eps_.ncmCommIf) < 0) {
        ELOG("UsbNcm", "failed to claim NCM comm interface %u", eps_.ncmCommIf);
        return false;
    }
    if (eps_.ncmDataIf != eps_.ncmCommIf && io_->claim(eps_.ncmDataIf) < 0) {
        ELOG("UsbNcm", "failed to claim NCM data interface %u", eps_.ncmDataIf);
        io_->release(eps_.ncmCommIf);
        return false;
    }
    if (eps_.ncmDataAlt > 0) {
        const int altRc = io_->setInterface(eps_.ncmDataIf, eps_.ncmDataAlt);
        if (altRc < 0) {
            ELOG("UsbNcm", "setInterface(%u, %u) failed: %d", eps_.ncmDataIf, eps_.ncmDataAlt, altRc);
        }
    }
    // CDC NCM SET_NTB_FORMAT = 0x84 (NTB-16 = 0x0000)
    io_->control(0x21, 0x84, 0x0000, eps_.ncmCommIf, nullptr, 0, 500);

    tapFd_ = openTapDevice(ifName_);
    if (tapFd_ < 0) {
        ELOG("UsbNcm", "failed to open /dev/net/tun (%s)", strerror(errno));
        if (eps_.ncmDataIf != eps_.ncmCommIf) io_->release(eps_.ncmDataIf);
        io_->release(eps_.ncmCommIf);
        return false;
    }
    configureTapInterface(ifName_);
    setTapFirewallRules(ifName_, true);

    running_.store(true);
    if (pthread_create(&usbRxThread_, nullptr, &UsbNcmTapBridge::usbRxThreadStub, this) == 0) {
        usbRxStarted_ = true;
    }
    if (pthread_create(&tapRxThread_, nullptr, &UsbNcmTapBridge::tapRxThreadStub, this) == 0) {
        tapRxStarted_ = true;
    }
    if (!usbRxStarted_ || !tapRxStarted_) {
        stop();
        return false;
    }
    ELOG("UsbNcm", "CDC-NCM TAP bridge up on %s (ep in=0x%02x out=0x%02x)", ifName_.c_str(), eps_.ncmInEp,
         eps_.ncmOutEp);
    return true;
}

void UsbNcmTapBridge::stop() {
    running_.store(false);
    if (!ifName_.empty() && tapFd_ >= 0) {
        setTapFirewallRules(ifName_, false);
    }
    if (tapFd_ >= 0) {
        close(tapFd_);
        tapFd_ = -1;
    }
    if (usbRxStarted_) {
        pthread_join(usbRxThread_, nullptr);
        usbRxStarted_ = false;
    }
    if (tapRxStarted_) {
        pthread_join(tapRxThread_, nullptr);
        tapRxStarted_ = false;
    }
    if (io_) {
        if (eps_.ncmDataIf != eps_.ncmCommIf) io_->release(eps_.ncmDataIf);
        io_->release(eps_.ncmCommIf);
        io_ = nullptr;
    }
}

void* UsbNcmTapBridge::usbRxThreadStub(void* user) {
    static_cast<UsbNcmTapBridge*>(user)->usbRxLoop();
    return nullptr;
}

void* UsbNcmTapBridge::tapRxThreadStub(void* user) {
    static_cast<UsbNcmTapBridge*>(user)->tapRxLoop();
    return nullptr;
}

void UsbNcmTapBridge::usbRxLoop() {
    std::vector<uint8_t> buf(16384);
    std::vector<std::vector<uint8_t> > frames;
    while (running_.load() && io_) {
        const int n = io_->readBulkOrInterrupt(eps_.ncmInEp, &buf[0], buf.size(), 100);
        if (n > 0) {
            if (cp::decodeNtb16(&buf[0], static_cast<size_t>(n), frames)) {
                for (size_t i = 0; i < frames.size(); ++i) {
                    const int fd = tapFd_;
                    if (fd >= 0 && !frames[i].empty()) {
                        const ssize_t wr = write(fd, &frames[i][0], frames[i].size());
                        (void)wr;
                    }
                }
            }
        } else if (n < 0 && n != -ETIMEDOUT && n != -EAGAIN) {
            break;
        }
    }
}

void UsbNcmTapBridge::tapRxLoop() {
    uint8_t frame[2048];
    std::vector<uint8_t> ntb;
    while (running_.load() && io_) {
        const int fd = tapFd_;
        if (fd < 0) break;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        const int pr = poll(&pfd, 1, 100);
        if (pr <= 0) continue;
        const ssize_t n = read(fd, frame, sizeof(frame));
        if (n <= 0) continue;
        cp::encodeNtb16(frame, static_cast<size_t>(n), txSeq_++, ntb);
        if (!ntb.empty()) {
            io_->writeBulkOrInterrupt(eps_.ncmOutEp, &ntb[0], ntb.size(), 500);
        }
    }
}

}  // namespace evo
