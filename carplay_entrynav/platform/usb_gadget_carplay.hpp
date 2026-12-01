// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// USB Role Switch -> DRA72x OTG Gadget (configfs: ffs.iap2 + ncm.0) -> FunctionFS iAP2 endpoints,
// ported from lvalen91/carplayd (flip6.sh, gadget.rs, iap2_ffs.c) for EntryNav2 (3.12.25-FR21.0).
#ifndef CP_ENTRYNAV_PLATFORM_USB_GADGET_CARPLAY_HPP
#define CP_ENTRYNAV_PLATFORM_USB_GADGET_CARPLAY_HPP

#include <stdint.h>

#include <string>

namespace evo {

class UsbGadgetCarPlay {
public:
    UsbGadgetCarPlay();
    ~UsbGadgetCarPlay();

    // Loads gadget modules, switches OTG to device/peripheral if supported, mounts configfs + functionfs,
    // writes iAP2 descriptors to ep0, binds UDC, and waits for iPhone host to open ep1/ep2.
    bool start(unsigned waitHostMs = 15000);
    void stop();

    int readIap2(uint8_t* buf, size_t maxLen, unsigned timeoutMs);
    int writeIap2(const uint8_t* data, size_t len);
    const std::string& netIfName() const { return netIf_; }
    bool active() const { return ep1_ >= 0 && ep2_ >= 0; }

private:
    int ep0_;
    int ep1_;  // OUT (read from iPhone host)
    int ep2_;  // IN  (write to iPhone host)
    std::string udcName_;
    std::string netIf_;
};

}  // namespace evo

#endif  // CP_ENTRYNAV_PLATFORM_USB_GADGET_CARPLAY_HPP
