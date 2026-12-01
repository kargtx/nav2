// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Userspace CDC-NCM (NTB16) over usbfs <-> Linux TAP (/dev/net/tun) bridge for EntryNav2
// (the 3.12.25-FR21.0 kernel ships tun.ko and g_ncm.ko, but lacks host cdc_ncm.ko).
#ifndef CP_ENTRYNAV_PLATFORM_USB_NCM_TAP_HPP
#define CP_ENTRYNAV_PLATFORM_USB_NCM_TAP_HPP

#include <pthread.h>

#include <atomic>
#include <string>

#include "cp_usb_protocol.hpp"
#include "usb_carplay.hpp"

namespace evo {

class UsbNcmTapBridge {
public:
    UsbNcmTapBridge();
    ~UsbNcmTapBridge();

    // Claims CDC-NCM comm/data interfaces on `io`, creates TAP interface (cpncm0),
    // configures 169.254.20.15/16 + IPv6 link-local, and starts TX/RX bridge threads.
    bool start(AppleUsbIo* io, const cp::UsbIap2Endpoints& eps, const std::string& ifName = "cpncm0");
    void stop();

    bool active() const { return running_.load(); }
    const std::string& ifName() const { return ifName_; }

private:
    static void* usbRxThreadStub(void* user);
    static void* tapRxThreadStub(void* user);
    void usbRxLoop();
    void tapRxLoop();

    AppleUsbIo* io_;
    cp::UsbIap2Endpoints eps_;
    std::string ifName_;
    int tapFd_;
    std::atomic<bool> running_;
    bool usbRxStarted_;
    bool tapRxStarted_;
    pthread_t usbRxThread_;
    pthread_t tapRxThread_;
    uint16_t txSeq_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_USB_NCM_TAP_HPP
